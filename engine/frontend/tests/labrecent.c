// frontend_labrecent — lab mode's "Recent" list (sm_param.h's recorder) on the real game data (SKIPs without the Melee disc):
// Fox walks up to Falco and jabs him in a Melee match through the frontend session.
//
//   frontend_labrecent [--iso melee.iso]
//
//   1. the recorder is presentation only: the same match with it off and on ends in the same bytes (the whole session state);
//   2. with it on, the list names what the sim read: Fox's attributes by field name (melee.attr.walk_max_vel, owner fox, the
//      shipped value) and the jab's hitbox arguments (melee.move.<offset>.damage, labelled with the action), both editable;
//   3. a rollback: restoring an earlier tick and resimulating it (the same inputs) leaves the list as it was (newest ticks,
//      ticks read in the window, values), only the raw read count grows;
//   4. off again: reads leave the table alone.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "labctl.h"
#include "melee_game.h"
#include "melee_script.h"
#include "sm_param.h"
#include "sm_imagepath.h"

#define TICKS 200
#define ROLL_FROM 150   // the match tick a rollback restores

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;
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

// Play the match to TICKS; with `roll`, then restore the snapshot of match tick ROLL_FROM and replay to the end. Returns the final
// session state (malloc'd).
static u8 *run(bool roll)
{
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_MELEE, 0);
    d.stage_game = MGAME_MELEE;
    static const char *const names[2] = { "fox", "falco" };
    for (s32 p = 0; p < 2; p++) {
        s32 kind = melee_kind_from_name(names[p]);
        s32 ro = session_roster_find(&s_content, MGAME_MELEE, kind);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_MELEE;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    fsession_start_loading(&s_run, &d);
    const size_t sz = fsession_state_size();
    u8 *mid = malloc(sz), *out = malloc(sz);
    static PadFrame ins[2000][SESSION_MAX_PLAYERS];
    memset(ins, 0, sizeof ins);
    s32 mt = -1, t = 0, t_mid = -1;
    for (int guard = 0; guard < 1500 && mt < TICKS; guard++, t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            if (mt >= 10) {   // Fox walks up to Falco, who stands, and jabs every 12 ticks
                const World *w0 = &s_run.sim.world;
                f32 dx = w0->entities[1].posture.pos.x - w0->entities[0].posture.pos.x;
                if (dx > 22.0f) in[0].sx = 127;
                else if (mt % 12 == 0) in[0].buttons = PAD_A;
            }
            if (mt == ROLL_FROM) fsession_save(&s_run, mid), t_mid = t;
        }
        memcpy(ins[t], in, sizeof in);
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        if (s_run.st.phase == SESSION_MATCH) mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
    }
    if (roll && t_mid >= 0) {
        fsession_load(&s_run, mid);
        for (s32 tt = t_mid; tt < t; tt++) fsession_step(&s_run, ins[tt]);
    }
    fsession_save(&s_run, out);
    free(mid);
    return out;
}

static SmParamRec s_a[LAB_RECENT_MAX], s_b[LAB_RECENT_MAX];

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool given = false;
    for (int i = 1; i < argc; i++) given |= !strcmp(argv[i], "--iso"), gamedata_arg(&paths, argc, argv, &i);
    struct stat st;
    const char *dflt = SM_IMAGE_MELEE();
    if (!given && stat(dflt, &st) == 0) {
        char *av[3] = { argv[0], (char *)"--iso", (char *)dflt };
        int i = 1;
        gamedata_arg(&paths, 3, av, &i);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    melee_tune_register();
    const size_t sz = fsession_state_size();

    printf("the recorder does not change the match\n");
    sm_param_enable(false);
    sm_param_clear();
    u8 *off = run(false);
    check(sm_param_count() == 0, "off: nothing recorded");
    sm_param_enable(true);
    u8 *on = run(false);
    check(memcmp(off, on, sz) == 0, "the final state with the recorder on is byte-identical to the one with it off");
    check(sm_param_count() > 0, "on: reads recorded");

    printf("what the list shows\n");
    const World *w = &s_run.sim.world;
    const u32 now = (u32)w->tick;
    const u32 n = sm_param_recent_window(s_a, LAB_RECENT_MAX, now, 10 * SM_PARAM_SEC_TICKS);
    bool walk = false, jab = false, ordered = true;
    u32 nattr = 0, nmove = 0, nother = 0;
    for (u32 i = 0; i < n; i++) {
        char nm[96], ow[48];
        u32 key, cown;
        const bool ed = lab_recent_describe(s_a[i].id, nm, sizeof nm, ow, sizeof ow, &key, &cown);
        const char *label = s_a[i].label ? sm_param_label_text(s_a[i].label) : "";
        if (i && s_a[i].last_tick > s_a[i - 1].last_tick) ordered = false;
        if (!strncmp(nm, "melee.attr.", 11)) nattr++;
        else if (!strncmp(nm, "melee.move.", 11)) nmove++;
        else nother++;
        if (!strcmp(nm, "melee.attr.walk_max_vel") && !strcmp(ow, "fox") && ed && key == SM_PK(SM_PK_MELEE_ATTR, sm_param_index(s_a[i].id))) {
            const u8 *ship = melee_attr_shipped(w, &w->entities[0]);
            walk = s_a[i].last == melee_attr_read(ship, sm_param_index(s_a[i].id), false);
        }
        if (strstr(nm, ".damage") && !strncmp(nm, "melee.move.", 11) && strstr(label, "Attack11") && !strcmp(ow, "fox") && ed) jab = true;
        if (i < 12) printf("    %-34s %-6s %-26s %10.4g  tick %u  ticks %u\n", nm, ow, label, (double)s_a[i].last, (unsigned)s_a[i].last_tick, (unsigned)s_a[i].win);
    }
    printf("  %u parameters read in the last 10 s: %u attributes, %u hitbox arguments, %u other\n", (unsigned)n, (unsigned)nattr, (unsigned)nmove, (unsigned)nother);
    check(ordered, "newest first");
    check(walk, "Fox's walk_max_vel is listed by name, owner fox, editable, with the shipped value");
    check(jab, "the jab's damage argument is listed (melee.move.<offset>.damage, labelled Attack11), editable");

    printf("a rollback re-reads without counting twice\n");
    u8 *rolled = run(true);
    check(memcmp(rolled, on, sz) == 0, "(the resim ends in the same state)");
    const u32 n2 = sm_param_recent_window(s_b, LAB_RECENT_MAX, (u32)s_run.sim.world.tick, 10 * SM_PARAM_SEC_TICKS);
    // (run() cleared nothing: clear and replay once straight, then once with the rollback, and compare the two lists)
    sm_param_clear();
    free(run(false));
    const u32 na = sm_param_recent_window(s_a, LAB_RECENT_MAX, (u32)s_run.sim.world.tick, 10 * SM_PARAM_SEC_TICKS);
    sm_param_clear();
    free(run(true));
    const u32 nb = sm_param_recent_window(s_b, LAB_RECENT_MAX, (u32)s_run.sim.world.tick, 10 * SM_PARAM_SEC_TICKS);
    bool same = na == nb && na > 0, more_reads = false;
    for (u32 i = 0; same && i < na; i++) {
        same = s_a[i].id == s_b[i].id && s_a[i].last_tick == s_b[i].last_tick && s_a[i].ticks == s_b[i].ticks && s_a[i].win == s_b[i].win &&
               s_a[i].last == s_b[i].last;
        more_reads |= s_b[i].count > s_a[i].count;
    }
    (void)n2;
    check(same, "the list after a rollback and resim equals the straight run's (ids, newest ticks, ticks read, values)");
    check(more_reads, "(the raw read count saw the resim's reads)");

    printf("off\n");
    sm_param_enable(false);
    const u32 held = sm_param_count();
    free(run(false));
    check(sm_param_count() == held, "off: a whole match leaves the table as it was");

    free(off), free(on), free(rolled);
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
