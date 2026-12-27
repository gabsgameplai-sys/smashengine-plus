// frontend_pausecam — the pause camera's synced controls (pausecam.h) over a Melee match:
//
//   frontend_pausecam [--iso melee.iso]
//
// A Fox vs Marth match on Final Destination (SKIP without the Melee disc). P1 pauses; then (claims melee.pause.camera):
//   1. the stage's pause numbers come from its grGroundParam (40 / 100 / 200, up 0, down 45, across 68);
//   2. the pause opens on the pauser at the stage's starting distance, 14.04 degrees above;
//   3. the stick turns it freely (ours: all the way round, 85 degrees up or down at most); X held zooms out to the maximum, Y back in to the minimum;
//   4. R and L step to the next and previous fighter (the view reset); the other player's pad moves nothing;
//   5. START resumes;
//   6. rollback: restoring a state 6 ticks back after every tick and resimulating gives the same controls, bit for bit;
//   7. the view: centred on the fighter, the eye at the controls' distance.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "pausecam.h"

#define K 6
#define TICKS 420

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_a, s_b;
static u8 *s_ring[K + 1];
static PadFrame s_in[TICKS][SESSION_MAX_PLAYERS];
typedef struct Ctl { s8 target; u8 paused; f32 yaw, pitch, dist; } Ctl;
static Ctl s_ctl[TICKS];
static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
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

// The script, by ticks since the match began (u): P1 pauses at 20 and works the camera.
enum { U_PAUSE = 20, U_TURN = 30, U_DOWN = 110, U_ZOOM_OUT = 150, U_ZOOM_IN = 200, U_R = 260, U_P2 = 270, U_L = 290, U_RESUME = 320 };
static void script(const FSession *s, s32 t)
{
    PadFrame *in = s_in[t];
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    if (s->st.phase != SESSION_MATCH) return;
    const s32 u = (s32)(s->st.tick - s->st.phase_tick);
    if (u == U_PAUSE || u == U_RESUME) in[0].buttons = PAD_START;
    if (u >= U_TURN && u < U_TURN + 70) in[0].sx = 127, in[0].sy = 60;   // round to the right and up, past the stage's limits
    if (u >= U_DOWN && u < U_DOWN + 40) in[0].sy = -127;                 // back down
    if (u >= U_ZOOM_OUT && u < U_ZOOM_OUT + 40) in[0].buttons = PAD_X;
    if (u >= U_ZOOM_IN && u < U_ZOOM_IN + 50) in[0].buttons = PAD_Y;
    if (u == U_R) in[0].buttons = PAD_R;
    if (u >= U_P2 && u < U_P2 + 10) in[1].sx = 127, in[1].buttons = PAD_X | PAD_R;   // not the owner: nothing
    if (u == U_L) in[0].buttons = PAD_L;
}

static Ctl ctl_of(const FSession *s)
{
    const MenuState *m = &s->st.menus;
    return (Ctl){ m->pcam_target, m->paused, m->pcam_yaw, m->pcam_pitch, m->pcam_dist };
}
static bool near(f32 a, f32 b, f32 e) { return fabsf(a - b) < e; }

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
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;

    fsession_init(&s_a, &s_content, fa, 77);
    quick_start(&s_a);
    s32 m0 = -1;
    PauseCamParams pp = { 0 };
    bool open_ok = false, viewed = false, view_ok = false, p2_still = true;
    Ctl at[400];
    memset(at, 0, sizeof at);
    for (s32 t = 0; t < TICKS; t++) {
        script(&s_a, t);
        const bool was_match = s_a.st.phase == SESSION_MATCH;
        const s32 u = (s32)(s_a.st.tick - s_a.st.phase_tick);   // (the script's tick: the state below is after its input)
        step(&s_a, s_in[t]);
        s_ctl[t] = ctl_of(&s_a);
        if (!was_match || s_a.st.phase != SESSION_MATCH) continue;
        if (m0 < 0) m0 = t;
        if (u >= 0 && u < 400) at[u] = s_ctl[t];
        if (u == U_PAUSE) {
            pausecam_params(&s_a.sim.world, 0, &pp);
            open_ok = s_a.st.menus.paused && s_a.st.menus.pcam_target == 0 && near(s_a.st.menus.pcam_dist, 100.0F, 1e-3F) &&
                      near(s_a.st.menus.pcam_pitch, 14.036243F, 1e-3F) && s_a.st.menus.pcam_yaw == 0.0F;
        }
        if (u >= U_P2 && u < U_P2 + 10) p2_still &= !memcmp(&at[u], &at[U_P2 - 1], sizeof(Ctl));
        if (u == U_P2 + 5) {   // the view on Marth (the R before): his camera subject, the eye at the controls' distance
            CameraPersp match = { { 0.0F, 40.0F, 300.0F }, { 0.0F, 10.0F, 0.0F }, 30.0F, { 0 } }, v;
            viewed = pausecam_view(&s_a.st.menus, &s_a.sim.world, 1.0F, &match, &v);
            const f32 dx = v.eye.x - v.at.x, dy = v.eye.y - v.at.y, dz = v.eye.z - v.at.z;
            for (s32 i = 0; viewed && i < s_a.sim.world.nentities; i++) {
                const Entity *e = &s_a.sim.world.entities[i];
                if (e->kind == SM_KIND_FIGHTER && e->fighter.port == 1)
                    view_ok = near(v.at.x, e->posture.pos.x, 0.01F) && near(v.at.y, e->posture.pos.y + 12.0F, 0.01F) &&
                              near(sqrtf(dx * dx + dy * dy + dz * dz), s_a.st.menus.pcam_dist, 0.01F) && v.fovy_deg == 29.0F;
            }
        }
    }
    check(pp.ok && pp.dist_min == 40.0F && pp.dist_init == 100.0F && pp.dist_max == 200.0F && pp.pitch_up == 0.0F && pp.pitch_down == 45.0F &&
              pp.yaw_left == 68.0F && pp.yaw_right == 68.0F,
          "Final Destination's pause numbers from its grGroundParam (40 / 100 / 200, 0 / 45 / 68)");
    check(open_ok, "the pause opens on the pauser at 100, 14.04 degrees above");
    check(at[U_TURN + 1].yaw > 0.0F && at[U_TURN + 69].yaw > 68.0F && near(at[U_TURN + 69].pitch, 85.0F, 1e-4F),
          "the stick turns it freely: past the stage's 68 across, up to 85 above");
    {   // (Camera_8002BD88's rate at the start: (100 x 0.025 + 0.2) / 100 rad at full stick)
        const f32 want = (0.025F + 0.2F / 100.0F) * 57.29578F;
        check(near(at[U_TURN].yaw, want, 0.01F), "the first tick's turn is (distance x 0.025 + 0.2) along the sphere");
    }
    check(at[U_DOWN + 39].pitch < at[U_DOWN - 1].pitch - 50.0F, "down: no stage limit in the way");
    check(near(at[U_ZOOM_OUT + 39].dist, 200.0F, 1e-4F) && at[U_ZOOM_OUT].dist > 100.0F, "X held zooms out to the stage's 200");
    check(near(at[U_ZOOM_IN + 49].dist, 40.0F, 1e-4F), "Y held zooms in to its 40");
    check(at[U_R].target == 1 && at[U_R].yaw == 0.0F && near(at[U_R].dist, 100.0F, 1e-4F), "R: the next fighter, the view reset");
    check(p2_still, "the other player's stick, X and R move nothing");
    check(viewed && view_ok, "the view: Marth's camera subject (his position + 12), the eye at the distance, fov 29");
    check(at[U_L].target == 0, "L: back to the previous fighter");
    check(!at[U_RESUME].paused && at[U_RESUME - 1].paused, "START resumes");

    // rollback: restore K ticks back after every tick and resimulate them
    fsession_init(&s_b, &s_content, fa, 77);
    quick_start(&s_b);
    bool same = true;
    for (s32 t = 0; t < TICKS; t++) {
        fsession_save(&s_b, s_ring[t % (K + 1)]);
        step(&s_b, s_in[t]);
        if (t >= K && m0 >= 0 && t > m0) {
            fsession_load(&s_b, s_ring[(t - K + 1) % (K + 1)]);
            for (s32 r = t - K + 1; r <= t; r++) {
                fsession_save(&s_b, s_ring[r % (K + 1)]);
                step(&s_b, s_in[r]);
            }
        }
        Ctl c = ctl_of(&s_b);
        same &= !memcmp(&c, &s_ctl[t], sizeof c);
    }
    check(same, "rollback: the controls after every resim equal the plain run's, bit for bit");
    printf(s_fail ? "frontend_pausecam: %d FAILED\n" : "frontend_pausecam: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
