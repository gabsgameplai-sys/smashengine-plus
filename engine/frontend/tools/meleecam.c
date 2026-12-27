// meleecam — check Melee's match camera (engine/render/melee_camera.h) against a probe trace.
//
//   meleecam --iso ISO --inputs SCRIPT --trace EXPECTED.jsonl [--actual ACTUAL.jsonl] [--out OUT.jsonl]
//            [--tol UNITS] [--rel FRACTION] [--fov-tol DEG] [-v]
//
// The expected trace (probes/dolphin with the camera fields, probes/TRACE.md §2.4) has the game's
// camera every tick. The camera is run over the fighters of --actual (meleesim's output: our sim)
// or, without it, over the expected trace's own fighters (the camera alone, fed the game's
// fighters), and its eye, interest and fov are compared with the traced ones every tick. The
// script names the fighters and the stage, whose camera data come from the disc through the Melee
// module's match setup, as in a match (melee_camera_params, melee_camera_box); the stage's values
// are also checked against the traced StageInfo.cam_info.
//
// A tick passes when eye and interest are within --tol units (default 0.5) plus --rel (default 1%)
// of the traced eye's distance to its interest of the game's, on every axis, and fov within
// --fov-tol degrees (default 0.01). Pass/fail: every tick passes. Quakes
// (x.melee.translation) are left out on both sides: the game adds them to the CObj only.
//
// The stage's own subjects (Poke Floats' balloons) come from our stage stepped alongside, one stage frame a
// tick, as matchcam.c takes them from a World.
//
// The inputs from a trace record follow matchcam.c's from a World: box mode from the motion state,
// a spawn on the first tick and when Rebirth starts; Rebirth's box point (the platform's end,
// mv.co.common.x4, which traces don't carry) is where the fighter is on its first RebirthWait tick.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "matchcam.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "sm_json.h"

#define MAX_TICKS 20000

static Json *s_exp[MAX_TICKS], *s_act[MAX_TICKS];
static long s_nexp, s_nact;
static s32 s_kind[4] = { -1, -1, -1, -1 };
static char s_stage[32] = "last";

static void die(const char *m)
{
    fprintf(stderr, "meleecam: %s\n", m);
    exit(2);
}

static void load_script(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open the input script");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char *tok[8];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 8; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (n && !strcmp(tok[0], "fighters"))
            for (int i = 1; i < n && i <= 4; i++) s_kind[i - 1] = strcmp(tok[i], "-") ? melee_kind_from_name(tok[i]) : -1;
        else if (n > 1 && !strcmp(tok[0], "stage"))
            snprintf(s_stage, sizeof s_stage, "%s", tok[1]);
    }
    fclose(f);
}

static long load_trace(const char *path, Json **out)
{
    FILE *f = fopen(path, "r");
    if (!f) die("cannot open a trace");
    static char line[1 << 22];
    long n = 0;
    while (fgets(line, sizeof line, f)) {
        Json *j = json_parse(line);
        if (!j) continue;
        long t = (long)json_num(json_get(j, "tick"), -1);
        if (t >= 0 && t < MAX_TICKS) {
            out[t] = j;
            if (t + 1 > n) n = t + 1;
        }
    }
    fclose(f);
    return n;
}

static Vec3 jv3(const Json *a) { return (Vec3){ (f32)json_num(json_at(a, 0), 0), (f32)json_num(json_at(a, 1), 0), (f32)json_num(json_at(a, 2), 0) }; }

static const Json *fighter_rec(Json **tr, long n, long t, int port)
{
    if (t < 0 || t >= n || !tr[t]) return NULL;
    const Json *fs = json_get(tr[t], "fighters");
    for (int i = 0; fs && i < fs->nkids; i++) {
        const Json *f = &fs->kids[i];
        if ((int)json_num(json_get(f, "port"), -1) == port && (int)json_num(json_get(json_get(json_get(f, "x"), "melee"), "sub"), 0) == 0)
            return f;
    }
    return NULL;
}

// matchcam.c box_mode, from a trace record
static u8 box_mode(s32 s, s32 kind)
{
    if (s >= MS_DEADDOWN && s <= MS_DEADUP) return MCAM_BOX_KEEP;
    if (s >= MS_DEADUPSTAR && s <= 10) return MCAM_BOX_STAR;
    if (s == MS_SLEEP) return MCAM_BOX_OFF;
    if (s == MS_REBIRTH) return MCAM_BOX_AT;
    if (s == MS_THROWHI && kind == 4) return MCAM_BOX_KEEP;
    return MCAM_BOX_FOLLOW;
}

typedef struct Err { double max, sum; long n; } Err;
static void err_add(Err *e, double d)
{
    d = fabs(d);
    if (d > e->max) e->max = d;
    e->sum += d;
    e->n++;
}

int main(int argc, char **argv)
{
    const char *iso = NULL, *inputs = NULL, *exp = NULL, *act = NULL, *outp = NULL;
    double tol = 0.5, rel = 0.01, fov_tol = 0.01;
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) inputs = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) exp = argv[++i];
        else if (!strcmp(argv[i], "--actual") && i + 1 < argc) act = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "--tol") && i + 1 < argc) tol = atof(argv[++i]);
        else if (!strcmp(argv[i], "--rel") && i + 1 < argc) rel = atof(argv[++i]);
        else if (!strcmp(argv[i], "--fov-tol") && i + 1 < argc) fov_tol = atof(argv[++i]);
        else if (!strcmp(argv[i], "-v")) verbose = true;
        else die("usage: meleecam --iso ISO --inputs SCRIPT --trace EXPECTED [--actual ACTUAL] [--out OUT] [--tol U] [--rel R] [--fov-tol D] [-v]");
    }
    if (!iso || !inputs || !exp) die("--iso, --inputs and --trace are required");
    char err[256];
    if (melee_open(iso, err, sizeof err)) die(err);
    load_script(inputs);
    s_nexp = load_trace(exp, s_exp);
    Json **src = s_exp;
    long nsrc = s_nexp;
    if (act) {
        s_nact = load_trace(act, s_act);
        src = s_act;
        nsrc = s_nact;
    }
    long ticks = nsrc < s_nexp ? nsrc : s_nexp;
    if (!ticks || !json_get(s_exp[0], "camera")) die("the expected trace has no camera records");

    // The match's assets and a World holding one entity per fighter, for the camera data accessors.
    MatchAssets *as = calloc(1, sizeof *as);
    match_assets_init(as);
    if (melee_match_begin(as, err, sizeof err)) die(err);
    s32 chr[4] = { -1, -1, -1, -1 };
    for (int p = 0; p < 4; p++)
        if (s_kind[p] >= 0 && (chr[p] = melee_match_add_char(as, s_kind[p])) < 0) die("fighter not supported");
    if (melee_match_set_stage(as, s_stage, err, sizeof err)) die(err);
    melee_match_end(as);
    static Sim sim;
    sim_init(&sim, as, 0, 4 + MELEE_ITEM_SLOTS);
    World *w = &sim.world;
    Entity *ent[4] = { 0 };
    for (int p = 0; p < 4; p++)
        if (chr[p] >= 0) ent[p] = melee_spawn_fighter(w, (CharId)chr[p], p, v3(0, 0, 0), 1);
    MeleeCamStage st;
    if (!matchcam_stage(w, &st)) die("no camera data for the stage");
    f32 box[4][6];
    for (int p = 0; p < 4; p++)
        if (ent[p] && !melee_camera_box(w, ent[p], box[p])) die("no camera box for a fighter");

    // The stage's values against the game's StageInfo.cam_info (tick 0)
    int stage_bad = 0;
    const Json *ci = json_get(json_get(json_get(json_get(json_get(s_exp[0], "camera"), "x"), "melee"), "stage"), "cam_info");
    const Json *bl = json_get(json_get(json_get(json_get(json_get(s_exp[0], "camera"), "x"), "melee"), "stage"), "blast");
    if (ci) {
        f32 ox = (f32)json_num(json_at(ci, 4), 0), oy = (f32)json_num(json_at(ci, 5), 0);
        struct { const char *name; f32 ours, game; } chk[] = {
            { "left", st.left, (f32)json_num(json_at(ci, 0), 0) + ox }, { "right", st.right, (f32)json_num(json_at(ci, 1), 0) + ox },
            { "top", st.top, (f32)json_num(json_at(ci, 2), 0) + oy }, { "bottom", st.bottom, (f32)json_num(json_at(ci, 3), 0) + oy },
            { "centre.x", st.centre.x, ox }, { "centre.y", st.centre.y, oy },
            { "fov", st.fov, (f32)json_num(json_at(ci, 6), 0) }, { "pan", st.pan_deg, (f32)json_num(json_at(ci, 7), 0) },
            { "yaw_k (x20)", st.yaw_k, (f32)json_num(json_at(ci, 8), 0) }, { "pitch_k (x24)", st.pitch_k, (f32)json_num(json_at(ci, 9), 0) },
            { "track_ratio", st.track_ratio, (f32)json_num(json_at(ci, 10), 0) },
            { "fixed_zoom", st.fixed_zoom, (f32)json_num(json_at(ci, 11), 0) },
            { "track_smooth", st.track_smooth, (f32)json_num(json_at(ci, 12), 0) },
            { "zoom_min", st.zoom_min, (f32)json_num(json_at(ci, 13), 0) }, { "zoom_max", st.zoom_max, (f32)json_num(json_at(ci, 14), 0) },
            { "blast_top", st.blast_top, (f32)json_num(json_at(bl, 2), 0) + oy },
        };
        for (size_t i = 0; i < SM_ARRAY_COUNT(chk); i++) {
            bool ok = fabsf(chk[i].ours - chk[i].game) <= 1e-3F * (1.0F + fabsf(chk[i].game));
            if (!ok) stage_bad++;
            if (!ok || verbose) printf("stage %-14s ours %-12g game %-12g%s\n", chk[i].name, chk[i].ours, chk[i].game, ok ? "" : "  MISMATCH");
        }
    }

    FILE *out = outp ? fopen(outp, "w") : NULL;
    MeleeCam cam;
    mcam_init(&cam);
    s32 prev_state[4] = { -1, -1, -1, -1 };
    Err e_eye = { 0 }, e_int = { 0 }, e_fov = { 0 }, e_teye = { 0 }, e_tint = { 0 }, e_sub = { 0 };
    long bad = 0, first_bad = -1;
    for (long t = 0; t < ticks; t++) {
        MeleeCamFighter f[MCAM_MAX_SUBJECTS];
        memset(f, 0, sizeof f);
        // the stage's subjects (matchcam.c matchcam_fighters): our stage at this tick
        melee_ground_step(w);
        Vec2 spos[MCAM_MAX_SUBJECTS - MCAM_FIGHTER_SUBJECTS];
        bool son[MCAM_MAX_SUBJECTS - MCAM_FIGHTER_SUBJECTS];
        s32 ns = melee_ground_cam_subjects(w, spos, son, MCAM_MAX_SUBJECTS - MCAM_FIGHTER_SUBJECTS);
        for (s32 i = 0; i < ns; i++) {
            MeleeCamFighter *sf = &f[MCAM_FIGHTER_SUBJECTS + i];
            sf->box = MCAM_BOX_FIXED;
            sf->pos = spos[i];
            sf->data[0] = -30.0F, sf->data[1] = 30.0F, sf->data[2] = 30.0F, sf->data[3] = -30.0F;
            sf->data[4] = son[i] ? 1.0F : 0.0F;
            sf->spawn = t == 0;
        }
        s32 nsub = ns ? MCAM_FIGHTER_SUBJECTS + ns : 4;
        for (int p = 0; p < 4; p++) {
            const Json *r = fighter_rec(src, nsrc, t, p);
            if (!ent[p] || !r) continue;
            s32 s = (s32)json_num(json_get(r, "state"), 0);
            Vec3 pos = jv3(json_get(r, "pos"));
            f[p].box = box_mode(s, s_kind[p]);
            f[p].facing = (f32)json_num(json_get(r, "facing"), 1);
            f[p].scale = 1.0F;
            f[p].pos = (Vec2){ pos.x, pos.y };
            memcpy(f[p].data, box[p], sizeof box[p]);
            if (s == MS_REBIRTH)
                for (long u = t; u < nsrc; u++) {
                    const Json *q = fighter_rec(src, nsrc, u, p);
                    if (q && (s32)json_num(json_get(q, "state"), 0) == MS_REBIRTHWAIT) {
                        Vec3 end = jv3(json_get(q, "pos"));
                        f[p].pos = (Vec2){ end.x, end.y };
                        break;
                    }
                }
            f[p].spawn = t == 0 || (s == MS_REBIRTH && prev_state[p] != MS_REBIRTH);
            prev_state[p] = s;
        }
        if (t == 0) {
            // the snap sees the fighters where they spawned: the first record less its move
            MeleeCamFighter f0[MCAM_MAX_SUBJECTS];
            memcpy(f0, f, sizeof f0);
            for (int p = 0; p < 4; p++) {
                const Json *r = fighter_rec(src, nsrc, 0, p);
                Vec3 v = r ? jv3(json_get(json_get(r, "vel"), "self")) : v3(0, 0, 0);
                f0[p].pos.x -= v.x;
                f0[p].pos.y -= v.y;
            }
            mcam_start(&cam, &st, f0, nsub);
            for (int p = 0; p < 4; p++) f[p].spawn = false;
        }
        mcam_step(&cam, &st, f, nsub);

        const Json *gc = json_get(s_exp[t], "camera"), *gm = json_get(json_get(gc, "x"), "melee");
        Vec3 geye = jv3(json_get(gc, "eye")), gint = jv3(json_get(gc, "interest"));
        Vec3 gteye = jv3(json_get(gm, "target_eye")), gtint = jv3(json_get(gm, "target_interest"));
        f32 gfov = (f32)json_num(json_get(gc, "fov"), 0);
        const MeleeCamXform *x = &cam.t;
        f32 d[6] = { x->eye.x - geye.x, x->eye.y - geye.y, x->eye.z - geye.z, x->interest.x - gint.x, x->interest.y - gint.y,
                     x->interest.z - gint.z };
        // the allowance: --tol, plus --rel of the eye's distance to the interest (DESIGN §2.1's 1%)
        f32 dist = sqrtf((geye.x - gint.x) * (geye.x - gint.x) + (geye.y - gint.y) * (geye.y - gint.y) + (geye.z - gint.z) * (geye.z - gint.z));
        f32 allow = (f32)(tol + rel * dist);
        bool tick_bad = fabsf(x->fov - gfov) > fov_tol;
        for (int k = 0; k < 6; k++) {
            err_add(k < 3 ? &e_eye : &e_int, d[k]);
            tick_bad |= fabsf(d[k]) > allow;
        }
        err_add(&e_fov, x->fov - gfov);
        err_add(&e_teye, x->target_eye.x - gteye.x);
        err_add(&e_teye, x->target_eye.y - gteye.y);
        err_add(&e_teye, x->target_eye.z - gteye.z);
        err_add(&e_tint, x->target_interest.x - gtint.x);
        err_add(&e_tint, x->target_interest.y - gtint.y);
        // subjects by owner: position and extents
        const Json *subs = json_get(gm, "subjects");
        for (int i = 0; subs && i < subs->nkids; i++) {
            const Json *s = &subs->kids[i];
            int o = (int)json_num(json_get(s, "owner"), -1);
            if (o < 0 || o >= 4 || !cam.sub[o].used || (int)json_num(json_get(s, "state"), 0) != 0) continue;
            Vec3 sp = jv3(json_get(s, "pos"));
            err_add(&e_sub, cam.sub[o].pos.x - sp.x);
            err_add(&e_sub, cam.sub[o].pos.y - sp.y);
            const Json *ex = json_get(s, "ext");
            for (int k = 0; k < 5; k++) err_add(&e_sub, cam.sub[o].ext[k] - json_num(json_at(ex, k), 0));
        }
        if (tick_bad) {
            bad++;
            if (first_bad < 0) first_bad = t;
            if (verbose && bad <= 10)
                printf("tick %ld: eye (%.3f %.3f %.3f) game (%.3f %.3f %.3f); interest (%.3f %.3f) game (%.3f %.3f); fov %.3f game %.3f\n", t,
                       x->eye.x, x->eye.y, x->eye.z, geye.x, geye.y, geye.z, x->interest.x, x->interest.y, gint.x, gint.y, x->fov, gfov);
        }
        if (out)
            fprintf(out, "{\"tick\":%ld,\"eye\":[%.9g,%.9g,%.9g],\"interest\":[%.9g,%.9g,%.9g],\"fov\":%.9g,\"target_eye\":[%.9g,%.9g,%.9g],"
                         "\"target_interest\":[%.9g,%.9g,%.9g],\"bounds\":[%.9g,%.9g,%.9g,%.9g]}\n",
                    t, x->eye.x, x->eye.y, x->eye.z, x->interest.x, x->interest.y, x->interest.z, x->fov, x->target_eye.x, x->target_eye.y,
                    x->target_eye.z, x->target_interest.x, x->target_interest.y, x->target_interest.z, cam.bounds.x_min, cam.bounds.x_max,
                    cam.bounds.y_min, cam.bounds.y_max);
    }
    if (out) fclose(out);
    printf("%s (%s, %ld ticks, fighters from %s): eye max %.4f mean %.4f | interest max %.4f mean %.4f | fov max %.4f | "
           "target eye max %.4f, interest max %.4f | subjects max %.4f | %ld ticks over %.2f + %.0f%%%s\n",
           exp, s_stage, ticks, act ? "our sim" : "the trace", e_eye.max, e_eye.n ? e_eye.sum / (double)e_eye.n : 0.0, e_int.max,
           e_int.n ? e_int.sum / (double)e_int.n : 0.0, e_fov.max, e_teye.max, e_tint.max, e_sub.max, bad, tol, rel * 100.0,
           stage_bad ? " | STAGE PARAMS DIFFER" : "");
    if (bad) printf("  first failing tick %ld\n", first_bad);
    return bad || stage_bad ? 1 : 0;
}
