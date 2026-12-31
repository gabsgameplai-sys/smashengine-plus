// plan_test.c — the playtest launcher's logic without a window (tools/playtest/plan.h): ctest tools_playtest_plan.
#include "plan.h"
#include "rotation.h"

#include <stdio.h>
#include <string.h>

static int s_fail;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) {                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            s_fail++;                                                    \
        }                                                                \
    } while (0)

static int has(const PtArgv *v, const char *a)
{
    for (int i = 0; i < v->n; i++)
        if (!strcmp(v->a[i], a)) return i;
    return -1;
}

static const char *after(const PtArgv *v, const char *a)
{
    int i = has(v, a);
    return i >= 0 && i + 1 < v->n ? v->a[i + 1] : "";
}

static void test_layout(void)
{
    // a 1512x982 MacBook display: the menu bar (37) and no Dock below
    PtLayout l;
    pt_layout((PtRect){ 0, 37, 1512, 945 }, PT_TITLEBAR, &l);
    CHECK(l.engine.x == 0 && l.engine.y == 37 && l.engine.h == 472);
    CHECK(l.emu.x == 0 && l.emu.y == 37 + 472 && l.emu.h == 473);
    CHECK(l.engine.w == l.emu.w);
    // the content below the title bar is 16:9 (to the point)
    PtRect c = pt_content(l.engine, PT_TITLEBAR);
    CHECK(c.y == 37 + PT_TITLEBAR && c.h == 472 - PT_TITLEBAR);
    CHECK(c.w * 9 >= c.h * 16 - 9 && c.w * 9 <= c.h * 16 + 9);
    // the launcher takes the rest, on the right, the full height
    CHECK(l.launcher.x == l.engine.w && l.launcher.w == 1512 - l.engine.w && l.launcher.y == 37 && l.launcher.h == 945);
    // a 1920x1080 display with a Dock: the same split
    pt_layout((PtRect){ 0, 25, 1920, 980 }, PT_TITLEBAR, &l);
    CHECK(l.engine.h + l.emu.h == 980 && l.emu.y == l.engine.y + l.engine.h);
    CHECK(l.engine.w == (462 * 16 + 8) / 9);
    // a tall, narrow display: never more than two thirds of the width
    pt_layout((PtRect){ 0, 0, 900, 1600 }, PT_TITLEBAR, &l);
    CHECK(l.engine.w == 600 && l.launcher.w == 300);
    // a second display left of the main one (negative x) keeps its origin
    pt_layout((PtRect){ -1920, 0, 1920, 1080 }, PT_TITLEBAR, &l);
    CHECK(l.engine.x == -1920 && l.launcher.x == -1920 + l.engine.w);
}

static void test_session(void)
{
    PtSession s;
    pt_session_defaults(&s);
    PtArgv v;
    CHECK(!pt_session_argv(&s, "python3", "tools/dev/smdev.py", &v));   // no fighter
    snprintf(s.fighter, sizeof s.fighter, "fox");
    pt_layout((PtRect){ 0, 37, 1512, 945 }, PT_TITLEBAR, &s.layout);
    // each game: `smdev verify GAME fox` with the window frames; the emulator CPU only where the route has one
    for (int g = 0; g < PT_GAMES; g++) {
        s.game = g;
        s.emu_cpu = 5;
        CHECK(pt_session_argv(&s, "python3", "tools/dev/smdev.py", &v));
        CHECK(!strcmp(v.a[0], "python3") && !strcmp(v.a[1], "tools/dev/smdev.py") && !strcmp(v.a[2], "verify"));
        CHECK(!strcmp(v.a[3], kPtGameKeys[g]) && !strcmp(v.a[4], "fox"));
        char eng[64], emu[64];
        snprintf(eng, sizeof eng, "%d,%d,%d,%d", s.layout.engine.x, s.layout.engine.y, s.layout.engine.w, s.layout.engine.h);
        snprintf(emu, sizeof emu, "%d,%d,%d,%d", s.layout.emu.x, s.layout.emu.y, s.layout.emu.w, s.layout.emu.h);
        CHECK(!strcmp(after(&v, "--engine-window"), eng));
        CHECK(!strcmp(after(&v, "--emu-window"), emu));
        if (g <= PT_BRAWL) CHECK(!strcmp(after(&v, "--emu-cpu"), "5"));
        else CHECK(has(&v, "--emu-cpu") < 0);   // (Smash 4's and Ultimate's route: always a CPU, no level)
        CHECK(has(&v, "--start") < 0 && has(&v, "--dsu-port") < 0 && has(&v, "--headless") < 0 && has(&v, "--fake") < 0);
        CHECK(has(&v, "--record") < 0);   // (our side's recording is opt-in)
    }
    // the options, as smdev's flags
    s.game = PT_MELEE;
    s.emu_cpu = 5;
    s.solo = s.dummies = s.human2 = true;
    s.start = 2;
    s.dsu_port = 27760;
    s.arrange = false;
    snprintf(s.opponent, sizeof s.opponent, "sheik");
    snprintf(s.opponents, sizeof s.opponents, "ssb64:pikachu");
    snprintf(s.stage, sizeof s.stage, "battlefield");
    s.record = true;
    snprintf(s.opponent, sizeof s.opponent, "sheik k");   // (a value that needs quoting)
    snprintf(s.fake, sizeof s.fake, "demo");
    s.headless = s.no_emulator = true;
    s.seconds = 12.5;
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v));
    CHECK(!strcmp(after(&v, "--opponent"), "sheik k") && !strcmp(after(&v, "--opponents"), "ssb64:pikachu"));
    CHECK(!strcmp(after(&v, "--stage"), "battlefield") && has(&v, "--solo") > 0 && has(&v, "--dummies") > 0);
    CHECK(!strcmp(after(&v, "--human-port"), "2") && has(&v, "--emu-cpu") < 0);   // (P2 is pad 2 on both sides)
    int game0 = s.game;
    s.game = PT_ULTIMATE;   // (Ultimate too: smdev passes --human 2 to the emulator route, whose player 2 stays human)
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v));
    CHECK(!strcmp(after(&v, "--human-port"), "2") && has(&v, "--emu-cpu") < 0);
    s.game = game0;
    CHECK(!strcmp(after(&v, "--start"), "mirror") && !strcmp(after(&v, "--dsu-port"), "27760"));
    CHECK(has(&v, "--engine-window") < 0 && has(&v, "--emu-window") < 0 && has(&v, "--bots-on") < 0);
    CHECK(!strcmp(after(&v, "--mute"), "emu"));   // (the emulator starts muted by default)
    s.start = 1;   // our app first (smdev's default is the emulator: no flag)
    s.bots_on = true;
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v));
    CHECK(!strcmp(after(&v, "--start"), "engine") && has(&v, "--bots-on") > 0);
    s.human2 = false;   // the emulator's CPU level again
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v) && !strcmp(after(&v, "--emu-cpu"), "5") && has(&v, "--human-port") < 0);
    s.start = 2;
    s.bots_on = false;
    CHECK(!strcmp(after(&v, "--fake"), "demo") && has(&v, "--headless") > 0 && has(&v, "--no-emulator") > 0);
    CHECK(!strcmp(after(&v, "--seconds"), "12.5") && has(&v, "--record") > 0 && has(&v, "--report-dir") < 0);
    CHECK(pt_control_port(&s) == 27762);
    char line[2048];
    pt_argv_join(&v, line, sizeof line);
    CHECK(strstr(line, "python3 smdev.py verify melee fox ") == line);
    CHECK(strstr(line, "--opponent 'sheik k'") != NULL);
    // a queue: the games asked for that have the fighter, in game order; per-game fields cleared
    PtSession q[PT_GAMES];
    unsigned games = (1u << PT_ULTIMATE) | (1u << PT_SSB64) | (1u << PT_BRAWL) | (1u << PT_SM4SH);
    unsigned fighter_in = ~(1u << PT_BRAWL);
    int n = pt_queue(&s, games, fighter_in, q, PT_GAMES);
    CHECK(n == 3 && q[0].game == PT_SSB64 && q[1].game == PT_SM4SH && q[2].game == PT_ULTIMATE);
    for (int i = 0; i < n; i++) {
        CHECK(!q[i].stage[0] && !q[i].opponents[0] && !strcmp(q[i].fighter, "fox") && !strcmp(q[i].opponent, "sheik k"));
        CHECK(q[i].record);
        CHECK(pt_session_argv(&q[i], "python3", "smdev.py", &v) && !strcmp(v.a[3], kPtGameKeys[q[i].game]));
    }
    CHECK(pt_queue(&s, 0x1F, 0x1F, q, 2) == 2);
}

static void test_reading(void)
{
    char p[256];
    CHECK(pt_parse_output_line("verify melee fox: session /Volumes/x/playtest/melee/fox/2026-10-07-120000\n", p, sizeof p) == 1);
    CHECK(!strcmp(p, "/Volumes/x/playtest/melee/fox/2026-10-07-120000"));
    CHECK(pt_parse_output_line("session over: 2 markers; session folder /Volumes/x/playtest/melee/fox/2026-10-07-120000", p, sizeof p) == 2);
    CHECK(!strcmp(p, "/Volumes/x/playtest/melee/fox/2026-10-07-120000"));
    CHECK(pt_parse_output_line("  ended in 0.6 s (our app 0.2 s, the emulator 0.5 s, the router 0.0 s)", p, sizeof p) == 0);
    CHECK(pt_parse_output_line("  engine side: melee:fox ssb64:mario", p, sizeof p) == 0);
    PtRouterStatus st;
    CHECK(pt_parse_status("ok mode=emu markers=3 source=adapter adapter=closed why=busy ports=1010 reports=1234 engine_clients=1 "
                          "n64_clients=0 dsu_clients=2", &st));
    CHECK(st.ok && !strcmp(st.mode, "emu") && st.markers == 3 && !strcmp(st.source, "adapter") && !strcmp(st.adapter, "closed"));
    CHECK(!strcmp(st.why, "busy") && st.ports[0] && !st.ports[1] && st.ports[2] && !st.ports[3] && st.reports == 1234);
    CHECK(st.engine_clients == 1 && st.n64_clients == 0 && st.dsu_clients == 2 && !st.cpus[0] && !st.emu_cpus[0]);
    CHECK(pt_parse_status("ok mode=engine markers=0 places=1 speed=0.25x paused=1 steps=0 source=fake adapter=closed ports=1000", &st));
    CHECK(!strcmp(st.speed, "0.25x") && st.paused);
    CHECK(pt_parse_status("ok mode=engine markers=0 source=fake adapter=closed ports=1000", &st) && !st.speed[0] && !st.paused);
    CHECK(pt_parse_status("ok mode=engine markers=0 source=fake adapter=closed ports=1000", &st) && !st.has_rotate);   // an older router
    CHECK(pt_parse_status("ok mode=mirror markers=0 source=fake adapter=closed ports=1000 rotate=-2", &st) && st.has_rotate && st.rotate == -2);
    CHECK(pt_parse_status("ok mode=emu markers=0 source=fake adapter=closed ports=1000 reports=9 engine_clients=1 n64_clients=0 "
                          "probe_clients=1 dsu_clients=1 cpus=2:off,3:on,4:off emu_cpus=2:on", &st));
    CHECK(st.probe_clients == 1 && st.dsu_clients == 1 && !strcmp(st.cpus, "2:off,3:on,4:off") && !strcmp(st.emu_cpus, "2:on"));
    CHECK(!st.sound_engine[0] && !st.sound_emu[0]);   // (an older router: no sound)
    CHECK(pt_parse_status("ok mode=emu markers=0 source=fake adapter=closed ports=1000 lock=on sound_engine=off sound_emu=on", &st));
    CHECK(!strcmp(st.sound_engine, "off") && !strcmp(st.sound_emu, "on"));
    CHECK(pt_parse_status("ok mode=engine markers=0 source=fake adapter=closed ports=1000 reports=5 engine_clients=0 n64_clients=0 "
                          "dsu_clients=0", &st) && !st.why[0]);   // (an older router: no why=)
    CHECK(!pt_parse_status("ok marker 4", &st) && !pt_parse_status("error: x", &st));
    PtMarker m;
    CHECK(pt_parse_marker("{\"t\":12.500000,\"ev\":\"marker\",\"n\":2,\"mode\":\"emu\",\"by\":\"cli\",\"note\":\"late ledge\"}", &m));
    CHECK(m.n == 2 && m.t > 12.49 && m.t < 12.51 && !strcmp(m.mode, "emu") && !strcmp(m.by, "cli") && !strcmp(m.note, "late ledge"));
    CHECK(pt_parse_marker("{\"t\":1.0,\"ev\":\"marker\",\"n\":1,\"mode\":\"engine\",\"by\":\"pad\"}", &m) && !m.note[0]);
    CHECK(!pt_parse_marker("{\"t\":1.0,\"ev\":\"switch\",\"mode\":\"emu\",\"by\":\"pad\"}", &m));
    CHECK(!pt_parse_marker("{\"t\":1.0,\"p\":1,\"to\":\"engine\",\"pad\":[0,0,0,0,0,0,0]}", &m));
    CHECK(pt_game_parse("sm4sh") == PT_SM4SH && pt_game_parse("smash4") < 0);
}

// The warm pool (docs/PLAYTEST.md "Warm pool"): the fighter queue, the window of items kept warm, smdev --warm's lines.
static void test_pool(void)
{
    PtSession base;
    pt_session_defaults(&base);
    base.game = PT_ULTIMATE;
    snprintf(base.stage, sizeof base.stage, "end");
    base.human2 = true;
    base.warm = true;
    snprintf(base.fighter, sizeof base.fighter, "mario");
    // the next fighters in the list order, the same settings, the fighter changed
    const char *ids[] = { "mario", "donkey", "link", "samus", "yoshi" };
    PtSession q[8];
    int n = pt_fighter_queue(&base, ids, 5, 2, q, 8);
    CHECK(n == 3 && !strcmp(q[0].fighter, "link") && !strcmp(q[1].fighter, "samus") && !strcmp(q[2].fighter, "yoshi"));
    CHECK(q[2].game == PT_ULTIMATE && !strcmp(q[2].stage, "end") && q[2].human2 && q[2].warm);
    CHECK(pt_fighter_queue(&base, ids, 5, 0, q, 2) == 2 && !strcmp(q[1].fighter, "donkey"));   // (max)
    CHECK(pt_fighter_queue(&base, ids, 5, 5, q, 8) == 0);                                       // (past the end)
    // --warm reaches smdev for Ultimate only
    PtArgv v;
    CHECK(pt_session_argv(&q[0], "python3", "smdev.py", &v) && has(&v, "--warm") > 0);
    PtSession m = q[0];
    m.game = PT_MELEE;
    CHECK(pt_session_argv(&m, "python3", "smdev.py", &v) && has(&v, "--warm") < 0);
    q[0].warm = false;
    CHECK(pt_session_argv(&q[0], "python3", "smdev.py", &v) && has(&v, "--warm") < 0);

    // the window: the `depth` items after the current one, waiting, in a pool game
    PtPoolItem it[6] = { { PT_ULTIMATE, false, PT_POOL_IN_USE }, { PT_ULTIMATE, true, 0 }, { PT_ULTIMATE, true, 0 },
                         { PT_ULTIMATE, true, 0 }, { PT_MELEE, true, 0 }, { PT_ULTIMATE, true, 0 } };
    bool want[6];
    CHECK(pt_pool_want(it, 6, 0, 2, want) == 2 && !want[0] && want[1] && want[2] && !want[3]);
    // nothing started yet: items 0 .. depth (the first is started through the pool too)
    CHECK(pt_pool_want(it, 6, -1, 2, want) == 2 && !want[0] && want[1] && want[2]);   // (item 0 is not waiting here)
    it[0].waiting = true;
    CHECK(pt_pool_want(it, 6, -1, 2, want) == 3 && want[0] && want[1] && want[2] && !want[3]);
    it[0].waiting = false;
    // moving on: item 1 in use, 2 and 3 in the window; a game without a pool is never wanted
    it[1].waiting = false;
    CHECK(pt_pool_want(it, 6, 1, 2, want) == 2 && !want[1] && want[2] && want[3]);
    CHECK(pt_pool_want(it, 6, 2, 2, want) == 1 && want[3] && !want[4]);
    CHECK(pt_pool_want(it, 6, 3, 2, want) == 1 && !want[4] && want[5]);
    // the queue stopped (the rest skipped: not waiting) wants nothing; depth 0 is no pool
    for (int i = 2; i < 6; i++) it[i].waiting = false;
    CHECK(pt_pool_want(it, 6, 1, 2, want) == 0 && !want[2] && !want[3]);
    for (int i = 2; i < 6; i++) it[i].waiting = true;
    CHECK(pt_pool_want(it, 6, 1, 0, want) == 0);
    CHECK(pt_pool_want(it, 6, 5, 2, want) == 0);   // (the last item: nothing after it)
    // Smash 4 has a pool too, with a depth of its own: the next waiting item's game picks it
    CHECK(pt_pool_game(PT_SM4SH) && pt_pool_game(PT_ULTIMATE) && !pt_pool_game(PT_MELEE));
    int depths[PT_GAMES] = { 0, 0, 0, PT_POOL_DEPTH_SM4SH, PT_POOL_DEPTH };
    PtPoolItem s4[4] = { { PT_SM4SH, false, PT_POOL_IN_USE }, { PT_SM4SH, true, 0 }, { PT_SM4SH, true, 0 }, { PT_ULTIMATE, true, 0 } };
    CHECK(pt_pool_depth_for(s4, 4, 0, depths) == PT_POOL_DEPTH_SM4SH);
    CHECK(pt_pool_want(s4, 4, 0, pt_pool_depth_for(s4, 4, 0, depths), want) == 1 && want[1] && !want[2]);
    s4[1].waiting = s4[2].waiting = false;
    CHECK(pt_pool_depth_for(s4, 4, 0, depths) == PT_POOL_DEPTH);   // (the next waiting one is Ultimate's)
    s4[3].waiting = false;
    CHECK(pt_pool_depth_for(s4, 4, 0, depths) == 0);

    // smdev --warm's lines
    int slot = -1;
    CHECK(pt_parse_warm_line("warm ultimate mario: booting (emu_match pid 12); SIGUSR1 starts the session", &slot) == PT_POOL_BOOTING);
    CHECK(pt_parse_warm_line("warm: slot 4 (Eden pid 99, windowed)", &slot) == PT_POOL_BOOTING && slot == 4);
    CHECK(pt_parse_warm_line("warm: slot 1 (Cemu pid 98, windowed)", &slot) == PT_POOL_BOOTING && slot == 1);
    CHECK(pt_parse_warm_line("warm: ready (13.9 s): the match waits at its start", &slot) == PT_POOL_READY);
    CHECK(pt_parse_warm_line("warm: stopped (2.1 s)", &slot) == PT_POOL_NONE);
    CHECK(pt_parse_warm_line("warm: the emulator side ended before the session (exit 1): x", &slot) == PT_POOL_FAILED);
    CHECK(pt_parse_warm_line("warm: go (ready, 16.2 s after the start)", &slot) == -1);
    CHECK(pt_parse_warm_line("verify ultimate mario: session /x", &slot) == -1);
    CHECK(!strcmp(kPtPoolNames[PT_POOL_READY], "ready") && !strcmp(kPtPoolNames[PT_POOL_IN_USE], "in use"));

    // one boot at a time: no new warm item while another boots, the session's own boots, or a stopped one still frees its slot
    PtPoolItem b[3] = { { PT_ULTIMATE, false, PT_POOL_IN_USE }, { PT_ULTIMATE, true, PT_POOL_READY }, { PT_ULTIMATE, true, 0 } };
    CHECK(pt_pool_may_start(b, 3, false, 0));
    CHECK(!pt_pool_may_start(b, 3, true, 0));
    CHECK(!pt_pool_may_start(b, 3, false, 1));
    b[1].pool = PT_POOL_BOOTING;
    CHECK(!pt_pool_may_start(b, 3, false, 0));
    b[1].pool = PT_POOL_STARTING;
    CHECK(!pt_pool_may_start(b, 3, false, 0));
    b[1].pool = PT_POOL_FAILED;   // (a failed one is left alone: it boots nothing)
    CHECK(pt_pool_may_start(b, 3, false, 0));

    // emu_match --park's output: the boot's steps, a retry, ready, the go
    PtParkProgress pp;
    char d[160];
    pt_parse_park_out("", &pp);
    CHECK(!pp.launched && !pt_park_booting(&pp));
    pt_park_describe(&pp, 0, d, sizeof d);
    CHECK(!strcmp(d, "starting"));
    const char *boot =
        "emu_match: ultimate: Eden pool slot 4 (/x)\n"
        "emu_match: park: Eden 65046 booting in slot 4 (its first boot: the Metal compiler cache is built, about a minute more); the match waits\n"
        "emu_match: park: step plugin 26.6 s\n";
    pt_parse_park_out(boot, &pp);
    CHECK(pp.launched && pp.cold && !strcmp(pp.step, "plugin") && pp.step_t > 26.5 && pp.step_t < 26.7 && pt_park_booting(&pp));
    pt_park_describe(&pp, 30.2, d, sizeof d);
    CHECK(!strcmp(d, "booting 30 s: game starting"));
    const char *more =
        "emu_match: park: Eden 1 booting in slot 4; the match waits at its start until SIGUSR1\n"
        "emu_match: park: step plugin 4.3 s\n"
        "emu_match: park: step system startup 9.2 s\n"
        "emu_match: park: step demo taken over 11.2 s\n";
    pt_parse_park_out(more, &pp);
    CHECK(!pp.cold && !strcmp(pp.step, "demo taken over") && pp.step_t > 11.1 && pp.step_t < 11.3);
    pt_park_describe(&pp, 12, d, sizeof d);
    CHECK(!strcmp(d, "booting 12 s: match loading"));
    // Smash 4's pooled Cemu says the same lines with its own steps
    const char *cemu =
        "emu_match: sm4sh: Cemu pool slot 0 (/x)\n"
        "emu_match: park: Cemu 43399 booting in slot 0; the match waits at its start until SIGUSR1\n"
        "emu_match: park: step game loaded 3.7 s\n";
    pt_parse_park_out(cemu, &pp);
    CHECK(pp.launched && !pp.cold && !strcmp(pp.step, "game loaded") && pt_park_booting(&pp));
    pt_park_describe(&pp, 5, d, sizeof d);
    CHECK(!strcmp(d, "booting 5 s: game starting"));
    // a stall: killed and launched again (the steps start over); then ready, then the go from the match start
    const char *retry =
        "emu_match: park: Eden 1 booting in slot 4; the match waits at its start until SIGUSR1\n"
        "emu_match: park: retry: no match start 90 s after the launch; Eden 1 killed, Eden 2 booting in slot 4 (the one retry)\n"
        "emu_match: park: step title 10.4 s\n";
    pt_parse_park_out(retry, &pp);
    CHECK(pp.retries == 1 && !strcmp(pp.step, "title") && pt_park_booting(&pp));
    pt_park_describe(&pp, 11, d, sizeof d);
    CHECK(!strcmp(d, "booting 11 s (retried): title screen"));
    const char *ready =
        "emu_match: park: Eden 1 booting in slot 4; x\n"
        "emu_match: park: ready: waiting at the match's start, 16.1 s after the launch\n";
    pt_parse_park_out(ready, &pp);
    CHECK(pp.ready && !pp.started && !pt_park_booting(&pp));
    char both[512];
    snprintf(both, sizeof both, "%semu_match: park: go (from the match start), 30.0 s after the launch\n", ready);
    pt_parse_park_out(both, &pp);
    CHECK(pp.gone && pp.started);
    pt_park_describe(&pp, 0, d, sizeof d);
    CHECK(!strcmp(d, "match running"));
    // the go while booting (Next fighter before it was ready): booting until the match started
    const char *early =
        "emu_match: park: Eden 1 booting in slot 4; x\n"
        "emu_match: park: go (while still booting), 4.4 s after the launch\n"
        "emu_match: park: step plugin 4.5 s\n";
    pt_parse_park_out(early, &pp);
    CHECK(pp.gone && !pp.started && pt_park_booting(&pp));
    snprintf(both, sizeof both, "%semu_match: park: the match started 16.0 s after the launch (the go came while it booted)\n", early);
    pt_parse_park_out(both, &pp);
    CHECK(pp.started && !pt_park_booting(&pp));
    // two failed boots
    pt_parse_park_out("emu_match: park: Eden 1 booting in slot 4; x\n"
                      "emu_match: park: no match start 90 s after the launch; Eden 2 killed; the boot failed twice, giving up\n", &pp);
    CHECK(pp.failed && !pt_park_booting(&pp));
}

// The rotating opponents (engine/frontend/rotation.h, shared with our app; tools/dev/test_smdev.py checks the same table in
// Python) and the launcher's flags for them.
static void test_rotation(void)
{
    // n = 10: four batches of three, the last wrapping round to the list's start
    CHECK(rot_batches(10) == 4 && rot_batches(9) == 3 && rot_batches(3) == 1 && rot_batches(1) == 1 && rot_batches(0) == 0);
    int e[ROT_OPPONENTS];
    rot_batch_entries(10, 0, e);
    CHECK(e[0] == 0 && e[1] == 1 && e[2] == 2);
    rot_batch_entries(10, 2, e);
    CHECK(e[0] == 6 && e[1] == 7 && e[2] == 8);
    rot_batch_entries(10, 3, e);
    CHECK(e[0] == 9 && e[1] == 0 && e[2] == 1);   // (the short last batch wraps)
    // the router's position, negative included, wraps round the batches: next minus previous
    CHECK(rot_batch_of(10, 0) == 0 && rot_batch_of(10, 3) == 3 && rot_batch_of(10, 4) == 0 && rot_batch_of(10, 9) == 1);
    CHECK(rot_batch_of(10, -1) == 3 && rot_batch_of(10, -4) == 0 && rot_batch_of(10, -5) == 3);
    // a list under three repeats its entries (every batch has three opponents); an empty list is no batch
    rot_batch_entries(2, 0, e);
    CHECK(e[0] == 0 && e[1] == 1 && e[2] == 0);
    rot_batch_entries(1, rot_batch_of(1, 7), e);
    CHECK(e[0] == 0 && e[1] == 0 && e[2] == 0 && rot_batch_of(0, 5) == 0);
    // walking forward through a whole list and round: every entry is stood once per lap (a multiple of three)
    int seen[9] = { 0 };
    for (int net = 0; net < 3; net++) {
        rot_batch_entries(9, rot_batch_of(9, net), e);
        for (int i = 0; i < ROT_OPPONENTS; i++) seen[e[i]]++;
    }
    for (int i = 0; i < 9; i++) CHECK(seen[i] == 1);
    // the launcher's flags
    PtSession s;
    PtArgv v;
    pt_session_defaults(&s);
    snprintf(s.fighter, sizeof s.fighter, "kirby");
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v) && has(&v, "--rotate") < 0);
    s.rotate = true;
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v) && has(&v, "--rotate") > 0 && has(&v, "--rotate-list") < 0 && has(&v, "--rotate-cpus") < 0);
    s.rotate_cpus = true;
    snprintf(s.rotate_list, sizeof s.rotate_list, "melee:fox,melee:falco");
    CHECK(pt_session_argv(&s, "python3", "smdev.py", &v) && has(&v, "--rotate-cpus") > 0 && !strcmp(after(&v, "--rotate-list"), "melee:fox,melee:falco"));
}

int main(void)
{
    test_rotation();
    test_layout();
    test_session();
    test_reading();
    test_pool();
    if (s_fail) {
        fprintf(stderr, "tools_playtest_plan: %d failed\n", s_fail);
        return 1;
    }
    printf("tools_playtest_plan: ok\n");
    return 0;
}
