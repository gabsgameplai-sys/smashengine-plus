// frontend_melee_camera — Melee's match camera in the frontend (matchcam.h, melee_camera.h): its data
// from a match's assets, and its rollback design.
//
//   frontend_melee_camera [--iso melee.iso]
//
// A quick Fox vs Marth match on Final Destination (SKIP without the Melee disc): Fox runs back and
// forth and jumps, Marth walks off the right edge (a KO, then the revival platform) and back.
// Checks:
//   1. the stage's camera data read from the assets equal the game's (StageInfo.cam_info the Dolphin
//      probe logged on Final Destination: bounds -170..170 x -80..114, centre (0, 12), fov 30, pan -10,
//      x20 = x24 = 0.05, track ratio and fixed zoom 1.5, smoothing 1.8, zoom 83..1000), and Fox's
//      and Marth's camera boxes (ftData.x3C);
//   2. the camera runs every match tick, its eye stays between the stage's zoom limits and the
//      interpolated view hits both ends; Marth's box stays put while he is dead (DeadDown) and sits
//      at the platform's end point during Rebirth;
//   3. rollback: a run that restores the state K ticks back after every tick and resimulates them
//      (the camera stepped once per displayed tick, after the resim) gives a camera identical to the
//      plain run's, bit for bit; control: stepping the camera inside the resim as well differs;
//   4. mispredictions: a run that shows each tick with the inputs predicted (the last tick's
//      repeated), then rolls back and corrects, keeps the camera within 1 unit of the plain run's.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "matchcam.h"
#include "melee_game.h"

#define K 6
#define TICKS 1100

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_a, s_b;
static u8 *s_ring[K + 1];
static PadFrame s_in[TICKS][SESSION_MAX_PLAYERS];
static MeleeCamXform s_plain[TICKS];

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

// Inputs by tick, from the match's start (u) once the session is in it.
static void script(const FSession *s, s32 t)
{
    PadFrame *in = s_in[t];
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    if (s->st.phase != SESSION_MATCH) return;
    s32 u = (s32)(s->st.tick - s->st.phase_tick);
    in[0].sx = (s8)((u / 50) % 2 ? -127 : 127);
    if (u % 70 == 30) in[0].buttons = PAD_X;
    if (u > 100 && u < 180) in[1].sx = 127;   // off the right edge
    if (u > 620 && u < 700) in[1].sx = -80;   // back from the revival platform
}

static void step(FSession *s, const PadFrame *in)
{
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame p[SESSION_MAX_PLAYERS];
    memcpy(p, in, sizeof p);
    fsession_step(s, p);
}

static void quick_start(FSession *s)
{
    MenuState *m = &s->st.menus;
    s32 fox = session_cell_find_in(&s_content, "fox", MGAME_MELEE), marth = session_cell_find_in(&s_content, "marth", MGAME_MELEE);
    for (s32 i = 0; i < 2; i++) m->active[i] = m->ready[i] = 1, m->game[i] = MGAME_MELEE;
    m->pick[0] = (s16)fox;
    m->pick[1] = (s16)marth;
    m->stage = (s16)s_content.default_stage[MGAME_MELEE];
    MatchDesc d = fsession_desc_from_menus(s);
    fsession_start_loading(s, &d);
}

static bool xf_equal(const MeleeCamXform *a, const MeleeCamXform *b) { return !memcmp(a, b, sizeof *a); }
static f32 xf_dist(const MeleeCamXform *a, const MeleeCamXform *b)
{
    f32 d[6] = { a->eye.x - b->eye.x, a->eye.y - b->eye.y, a->eye.z - b->eye.z,
                 a->interest.x - b->interest.x, a->interest.y - b->interest.y, a->interest.z - b->interest.z };
    f32 m = 0.0F;
    for (int i = 0; i < 6; i++) m = fabsf(d[i]) > m ? fabsf(d[i]) : m;
    return m;
}

static bool near(f32 a, f32 b) { return fabsf(a - b) < 1e-3F; }

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    int fails = 0;

    // --- the plain run: one step, one camera tick ---
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_a, &s_content, fa, 77);
    quick_start(&s_a);
    static MatchCam cam;
    matchcam_reset(&cam);
    MeleeCamStage st = { 0 };
    bool stage_ok = false, boxes_ok = true, zoom_ok = true, dead_seen = false, dead_kept = true, rebirth_seen = false,
         rebirth_ok = true;
    s32 match_ticks = 0, first_match = -1, marth_prev = -1;
    Vec2 dead_pos = { 0 };
    for (s32 t = 0; t < TICKS; t++) {
        script(&s_a, t);
        step(&s_a, s_in[t]);
        bool in_match = s_a.st.phase == SESSION_MATCH && matchcam_tick(&cam, &s_a.sim.world);
        if (!in_match) continue;
        if (first_match < 0) first_match = t;
        match_ticks++;
        s_plain[t] = cam.cam.t;
        const World *w = &s_a.sim.world;
        if (!stage_ok) {
            stage_ok = matchcam_stage(w, &st);
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *e = &w->entities[i];
                f32 b[6];
                if (e->kind != SM_KIND_FIGHTER) continue;
                bool fox = melee_char(w, e)->base.kind == 1;
                // ftData.x3C: Fox (10, 22, -9, 16, -9, 11.2), Marth (12, 22, -9, 16, -9, 14)
                boxes_ok &= melee_camera_box(w, e, b) && near(b[0], fox ? 10.0F : 12.0F) && near(b[1], 22.0F) && near(b[2], -9.0F) &&
                            near(b[3], 16.0F) && near(b[4], -9.0F) && near(b[5], fox ? 11.2F : 14.0F);
            }
        }
        f32 z = cam.cam.t.eye.z - cam.cam.t.interest.z;
        if (t > first_match + 30 && (z < st.zoom_min - 1.0F || z > st.zoom_max + 1.0F || !isfinite(z))) zoom_ok = false;
        // Marth (port 1): dead, then reviving
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER || e->fighter.port != 1) continue;
            const MeleeCamSubject *sb = &cam.cam.sub[1];
            if (e->sm.id == MS_DEADDOWN) {
                if (marth_prev != MS_DEADDOWN) dead_pos = sb->pos;   // each KO: the box as it entered
                dead_seen = true;
                dead_kept &= sb->pos.x == dead_pos.x && sb->pos.y == dead_pos.y && sb->active;
            }
            Vec2 tg;
            if (melee_rebirth_target(e, &tg)) {
                rebirth_seen = true;
                rebirth_ok &= near(sb->pos.x, tg.x) && near(sb->pos.y, tg.y + 12.0F);   // Marth's y offset
            }
            marth_prev = e->sm.id;
        }
    }
    bool params_ok = stage_ok && near(st.left, -170) && near(st.right, 170) && near(st.top, 114) && near(st.bottom, -80) &&
                     near(st.centre.x, 0) && near(st.centre.y, 12) && near(st.fov, 30) && near(st.pan_deg, -10) &&
                     near(st.yaw_k, 0.05F) && near(st.pitch_k, 0.05F) && near(st.track_ratio, 1.5F) && near(st.fixed_zoom, 1.5F) &&
                     near(st.track_smooth, 1.8F) && near(st.zoom_min, 83) && near(st.zoom_max, 1000) && near(st.blast_top, 188);
    printf("%s stage camera data (Final Destination, as the probe logged it)\n", params_ok ? "ok  " : "FAIL");
    printf("%s camera boxes (ftData.x3C: Fox, Marth)\n", boxes_ok ? "ok  " : "FAIL");
    printf("%s camera ran %d match ticks, eye within the zoom limits\n", match_ticks > 900 && zoom_ok ? "ok  " : "FAIL", match_ticks);
    printf("%s dead box kept (seen %d), rebirth box at the platform's end (seen %d)\n",
           dead_seen && dead_kept && rebirth_seen && rebirth_ok ? "ok  " : "FAIL", dead_seen, rebirth_seen);
    fails += !params_ok + !boxes_ok + !(match_ticks > 900 && zoom_ok) + !(dead_seen && dead_kept && rebirth_seen && rebirth_ok);
    MeleeCamXform xa = cam.prev, xb = cam.cam.t, x0, x1;
    matchcam_view(&cam, 0.0F, &x0.eye, &x0.interest, &x0.fov);
    matchcam_view(&cam, 1.0F, &x1.eye, &x1.interest, &x1.fov);
    bool interp_ok = xf_dist(&x0, &xa) == 0.0F && xf_dist(&x1, &xb) == 0.0F && x0.fov == xa.fov && x1.fov == xb.fov;
    printf("%s interpolation ends\n", interp_ok ? "ok  " : "FAIL");
    fails += !interp_ok;

    // --- rollback every tick: restore K back, resim, then one camera tick (and the control) ---
    fsession_init(&s_b, &s_content, fa, 77);
    quick_start(&s_b);
    static MatchCam cb, cc;
    matchcam_reset(&cb);
    matchcam_reset(&cc);
    s32 same = 0, differ_ctrl = 0, compared = 0;
    for (s32 t = 0; t < TICKS; t++) {
        fsession_save(&s_b, s_ring[t % (K + 1)]);   // the state before tick t
        step(&s_b, s_in[t]);
        if (t >= K && s_b.st.phase == SESSION_MATCH) {
            fsession_load(&s_b, s_ring[(t - K + 1) % (K + 1)]);
            for (s32 r = t - K + 1; r <= t; r++) {
                step(&s_b, s_in[r]);
                if (s_b.st.phase == SESSION_MATCH) matchcam_tick(&cc, &s_b.sim.world);   // control: inside the resim
            }
        } else if (s_b.st.phase == SESSION_MATCH) {
            matchcam_tick(&cc, &s_b.sim.world);
        }
        if (s_b.st.phase != SESSION_MATCH || !matchcam_tick(&cb, &s_b.sim.world)) continue;
        compared++;
        same += xf_equal(&cb.cam.t, &s_plain[t]);
        differ_ctrl += !xf_equal(&cc.cam.t, &s_plain[t]);
    }
    bool rb_ok = compared == match_ticks && same == compared && differ_ctrl > 0;
    printf("%s rollback every tick (depth %d): camera identical on %d/%d ticks; control (stepped in the resim) differs on %d\n",
           rb_ok ? "ok  " : "FAIL", K, same, compared, differ_ctrl);
    fails += !rb_ok;

    // --- mispredictions: show a predicted tick, then correct it ---
    fsession_init(&s_b, &s_content, fa, 77);
    quick_start(&s_b);
    matchcam_reset(&cb);
    f32 worst = 0.0F;
    s32 shown = 0;
    for (s32 t = 0; t < TICKS; t++) {
        if (t > 0) {   // correct last tick: restore, resim with its real inputs
            fsession_load(&s_b, s_ring[0]);
            step(&s_b, s_in[t - 1]);
        }
        fsession_save(&s_b, s_ring[0]);
        step(&s_b, t > 0 ? s_in[t - 1] : s_in[t]);   // the prediction: last tick's inputs repeated
        if (s_b.st.phase != SESSION_MATCH || !matchcam_tick(&cb, &s_b.sim.world) || !s_plain[t].fov) continue;
        f32 d = xf_dist(&cb.cam.t, &s_plain[t]);
        worst = d > worst ? d : worst;
        shown++;
    }
    bool mp_ok = shown > 900 && worst < 1.0F;
    printf("%s mispredicted ticks shown then corrected: camera within %.3f units of the plain run's (%d ticks)\n",
           mp_ok ? "ok  " : "FAIL", worst, shown);
    fails += !mp_ok;

    printf("%s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
