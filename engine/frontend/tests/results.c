// frontend_results — a decided match of SSB64 fighters reaches the victory screen (ui/results_pool.h) with the match's KO and
// placement data, the screen rolls back like the rest of the session, and START returns to the
// character select (FRONTEND §3.8 M5).
//
//   frontend_results [--rom smash_64.z64]
//
// Script: a quick Mario vs Mario on Dream Land; P1 runs off the right edge every stock (four
// self-destructs), P2 stands still. Checks:
//   1. the game is decided and GAME! leads to SESSION_RESULTS, with P2 1st, P1 2nd, P1's four
//      falls counted as self-destructs, no KOs credited;
//   2. the results screen's draw list carries one kill-frame scene command (kf_check.h): with no KO and no hit by the
//      winner, the decided tick's failsafe, its pose in the run's store, the same after every resim;
//   3. START before RESULTS_GENERIC_START_TICK is ignored, after it returns to the character select;
//   4. a restore of tick t-K and a resim gives identical session bytes and draw lists all through
//      the match's end and the results screen; negative control: a flipped input bit diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "ui/results_pool.h"
#include "lap_check.h"
#include "kf_check.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

#define K 7
#define MAX_TICKS 6000

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static LapWatch s_lap;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
static UiDrawList s_dl;
static s32 s_results_t = -1;   // first tick in SESSION_RESULTS (run)
static s32 s_early_start = -1, s_late_start = -1;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static PadFrame script(s32 t, s32 port, s32 m)
{
    PadFrame p;
    memset(&p, 0, sizeof p);
    if (port == 0 && m > 20) p.sx = 127;
    if (port == 0 && m > 20 && m % 40 == 0) p.buttons = PAD_B;
    // START presses on the results screen: one too early, one once accepted
    if (port == 1 && (t == s_early_start || t == s_late_start)) p.buttons = PAD_START;
    return p;
}

static KfWatch s_kf;   // (the kill frames, kf_check.h)

static void step(FSession *s, s32 t, s32 flip)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    s32 m = t - FSESSION_LOAD_TICKS;
    for (s32 i = 0; i < SESSION_MAX_PLAYERS; i++) in[i] = script(t, i, m);
    // A jump the plain run does not have, for P2: P1 may be in SSB64's dead or revival states,
    // which ignore input, when the control runs.
    if (t == flip) in[1].buttons ^= PAD_X;
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, in);
    lap_push(s);   // (the victory lap: the survivors past the blast line, lap_check.h)
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("(no manifest: %s)\n", err);
    if (session_content_load_ssb64(&s_content, &s_manifest, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);

    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    kf_watch_init(&s_kf);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_init(&s_tmp, &s_content, fa, 99);
    // Both players in the select screen's state (as the app's --quick), straight into LOADING.
    MenuState *mm = &s_run.st.menus;
    s32 mario = session_cell_find(&s_content, "mario");
    for (s32 i = 0; i < 2; i++) mm->active[i] = mm->ready[i] = 1, mm->pick[i] = (s16)mario, mm->costume[i] = (s8)i;
    MatchDesc d = fsession_desc_from_menus(&s_run);
    fsession_start_loading(&s_run, &d);

    int fails = 0, resim_bad = 0, models_seen = 0;
    bool back_to_css = false, flipped_checked = false;
    s32 t = 0;
    for (; t < MAX_TICKS && !back_to_css; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        step(&s_run, t, -1);
        lap_watch(&s_lap, &s_run);
        s_dl = s_run.dl;
        if (s_run.st.phase == SESSION_RESULTS && s_results_t < 0) {
            s_results_t = t;
            s_early_start = t + 40;
            s_late_start = t + RESULTS_GENERIC_START_TICK + 2;
        }
        if (s_run.st.phase == SESSION_RESULTS && s_run.st.timer > 0) {
            s32 k = 0;
            for (s32 i = 0; i < s_dl.count; i++) k += s_dl.cmd[i].kind == UI_CMD_MODEL && s_dl.cmd[i].id == UI_MODEL_KILL_FRAME;
            if (k == 1) models_seen++;
            kf_results(&s_kf, &s_run, &s_dl);
        }
        if (s_results_t >= 0 && t > s_early_start && t < s_late_start && s_run.st.phase != SESSION_RESULTS) {
            printf("FAIL: an early START left the results screen at tick %d\n", (int)t);
            fails++;
            break;
        }
        if (s_results_t >= 0 && s_run.st.phase == SESSION_CSS) back_to_css = true;
        s32 u0 = t + 1 - K;
        if (u0 < 0 || back_to_css) continue;
        fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
        for (s32 u = u0; u <= t; u++) step(&s_tmp, u, -1);
        fsession_save(&s_run, s_a);
        fsession_save(&s_tmp, s_b);
        kf_compare(&s_kf, &s_run, &s_tmp);
        if (memcmp(s_a, s_b, n) || fsession_checksum(&s_run) != fsession_checksum(&s_tmp) || memcmp(&s_tmp.dl, &s_dl, sizeof s_dl)) {
            if (resim_bad++ < 3) printf("FAIL: resim %d..%d differs (phase %u)\n", (int)u0, (int)t, s_run.st.phase);
        }
        if (!flipped_checked && s_run.st.phase == SESSION_MATCH && t > 200) {
            flipped_checked = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0 + 1);
            if (fsession_checksum(&s_tmp) == fsession_checksum(&s_run)) {
                printf("FAIL: negative control: a flipped input did not change the session\n");
                fails++;
            }
        }
    }
    if (resim_bad) fails++;
    printf("victory lap: the latched result %s; the survivors past the blast line for %d lap ticks, never KO'd\n",
           s_lap.have && !s_lap.changes ? "stood" : "CHANGED", (int)s_lap.lap_ticks);
    if (!s_lap.have || s_lap.changes || !s_lap.pushed) {
        printf("FAIL: the victory lap (decided %d, changes %d, pushed %d)\n", (int)s_lap.have, (int)s_lap.changes, (int)s_lap.pushed);
        fails++;
    }
    const MatchStats *m = &s_run.st.stats;
    printf("results at tick %d; places %u/%u, falls %u/%u, sds %u/%u, kos %u/%u, winner P%u; back to CSS at %d\n",
           (int)s_results_t, m->place[0], m->place[1], m->falls[0], m->falls[1], m->sds[0], m->sds[1], m->kos[0], m->kos[1],
           (unsigned)m->winner + 1, back_to_css ? (int)t - 1 : -1);
    if (s_results_t < 0 || m->place[0] != 1 || m->place[1] != 0 || m->winner != 1 || m->falls[0] != FSESSION_STOCKS ||
        m->sds[0] != FSESSION_STOCKS || m->kos[0] || m->kos[1] || m->falls[1]) {
        printf("FAIL: results data\n");
        fails++;
    }
    if (!models_seen) {
        printf("FAIL: no kill-frame scene command on the results screen\n");
        fails++;
    }
    fails += kf_report(&s_kf);
    if (s_kf.src != KF_SRC_DECIDED) {
        printf("FAIL: no hit by the winner: the decided tick's failsafe expected (source %d)\n", (int)s_kf.src);
        fails++;
    }
    if (!back_to_css || (int)t - 1 != s_late_start) {
        printf("FAIL: START after tick %d did not return to the select screen on its tick\n", RESULTS_GENERIC_START_TICK);
        fails++;
    }
    printf(fails ? "FAIL\n" : "ok (resims of %d ticks through the match end and the results screen)\n", K);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    return fails != 0;
}
