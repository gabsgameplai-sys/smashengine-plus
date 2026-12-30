// playtest — the playtest launcher (docs/PLAYTEST.md §9): a small Dear ImGui window in front of `smdev verify`.
//
//   playtest [--select GAME:FIGHTER] [--queue GAME,GAME...] [--no-arrange]        the window
//   playtest --plan [--select GAME:FIGHTER] [--queue ...]                           print the sessions' commands, no window
//
// Pick a game and a fighter (data/fighters.toml) and the session's options (as `smdev verify`'s flags), then Start
// session: the launcher runs `smdev verify GAME FIGHTER ...` as a child, so the router, the emulator and our app start
// and stop, and the session folder is written, through the one code path the command line uses. With "Arrange windows" on, our app goes
// top-left on the main display, the emulator bottom-left (each half its usable height, 16:9 content), this window on
// the right: smdev passes the frames on (our app's --window-pos, emu_match.py --window into the emulator's own settings
// copy; no macOS permission). While a session runs: the router's state (the adapter, its ports, the routing), buttons
// for what the pad combos do (switch, mirror, marker), the markers so far, the session folder, End session (an
// interrupt to smdev, which stops only what it started and writes the session's facts into its folder). A queue runs
// one fighter through several games, one session each. Reports are written afterwards from the session folders.
//
// The warm pool of Smash 4 and Ultimate (--pool, "Warm pool"; docs/PLAYTEST.md "Warm pool"): Start session queues the chosen
// fighter and the ones after it in the list, with the same settings, and keeps the next --pool-depth of them (Ultimate 2,
// Smash 4 1) booted ahead of time (`smdev verify ... --warm`: each Eden or Cemu in a pool slot, parked at the match's start);
// Next fighter (Cmd/Ctrl+N) ends the
// session and starts the next one from the pool at once (a SIGUSR1 to its smdev).
//
// Tests and unattended runs (no window shown, never the focus): --headless [--screenshot PNG [--shot-after S]],
// --start, --fake SCRIPT, --session-headless, --no-emulator, --seconds S, --end-after S, --mark-after S, --auto-next,
// --exit-when-done, --usable X,Y,W,H (the display's usable area), --record, --root DIR (the tools' checkout),
// --python EXE, --no-engine, --next-after S (Next fighter S s into each session; --next-early: even while the next one still
// boots), --fighters N (the pool's queue length), --test-stop-warm S (a warm item stopped once S s after it was started, before
// its Eden boots, and left wanted: the pool must start it again).
// A headless run prints what it sees ("playtest: ...") on stderr.
#include <SDL3/SDL.h>

#ifdef __APPLE__
#include <OpenGL/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"

extern "C" {
#include "manifest.h"
#include "plan.h"
#include "sm_path.h"
}

extern char **environ;

#ifndef PT_TOOLS_ROOT
#define PT_TOOLS_ROOT "."
#endif
#define LOG_DIR "/tmp/smashengine/launcher"

// ------------------------------------------------------------------------------------------------------------ options

struct Opts {
    std::string root = PT_TOOLS_ROOT, python = "python3", select, queue, shot, fake;
    bool plan = false, headless = false, start = false, session_headless = false, no_emulator = false, no_arrange = false;
    bool record = false, no_engine = false, pool = false, pool_reverse = false;
    bool auto_next = false, exit_when_done = false, have_usable = false;
    double shot_after = 1.0, seconds = 0, end_after = 0, mark_after = 0, next_after = 0, test_stop_warm = 0;
    bool next_early = false;
    int dsu_port = 0, pool_depth = -1, fighters = 0;   // (pool_depth -1: each game's default)
    PtRect usable{};
};

static void usage(void)
{
    fputs("usage: playtest [--select GAME:FIGHTER] [--queue GAME,GAME...] [--no-arrange] [--root DIR] [--python EXE]\n"
          "                [--record] [--pool [--pool-depth N] [--pool-reverse]]\n"
          "       playtest --plan [--select GAME:FIGHTER] [--queue ...]     the sessions' commands, no window\n"
          "tests: --headless [--screenshot PNG [--shot-after S]] --start --fake SCRIPT --session-headless --no-emulator\n"
          "       --seconds S --end-after S --mark-after S --auto-next --exit-when-done --usable X,Y,W,H\n"
          "       --dsu-port N (the router's ports: N, N+1, N+2) --no-engine --next-after S [--next-early] --fighters N\n"
          "       --test-stop-warm S\n"
          "docs/PLAYTEST.md §9.\n",
          stderr);
}

static bool parse_opts(int argc, char **argv, Opts *o)
{
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : nullptr;
        auto need = [&]() -> const char * {
            if (!v) {
                fprintf(stderr, "playtest: %s needs a value\n", a.c_str());
                exit(2);
            }
            i++;
            return v;
        };
        if (a == "--plan") o->plan = true;
        else if (a == "--headless") o->headless = true;
        else if (a == "--start") o->start = true;
        else if (a == "--session-headless") o->session_headless = true;
        else if (a == "--no-emulator") o->no_emulator = true;
        else if (a == "--no-arrange") o->no_arrange = true;
        else if (a == "--auto-next") o->auto_next = true;
        else if (a == "--exit-when-done") o->exit_when_done = true;
        else if (a == "--select") o->select = need();
        else if (a == "--queue") o->queue = need();
        else if (a == "--screenshot") o->shot = need();
        else if (a == "--shot-after") o->shot_after = atof(need());
        else if (a == "--record") o->record = true;
        else if (a == "--pool") o->pool = true;
        else if (a == "--pool-depth") o->pool_depth = atoi(need());
        else if (a == "--pool-reverse") o->pool_reverse = true;
        else if (a == "--no-engine") o->no_engine = true;
        else if (a == "--next-after") o->next_after = atof(need());
        else if (a == "--next-early") o->next_early = true;
        else if (a == "--test-stop-warm") o->test_stop_warm = atof(need());
        else if (a == "--fighters") o->fighters = atoi(need());
        else if (a == "--fake") o->fake = need();
        else if (a == "--root") o->root = need();
        else if (a == "--python") o->python = need();
        else if (a == "--seconds") o->seconds = atof(need());
        else if (a == "--dsu-port") o->dsu_port = atoi(need());
        else if (a == "--end-after") o->end_after = atof(need());
        else if (a == "--mark-after") o->mark_after = atof(need());
        else if (a == "--usable") {
            PtRect r{};
            if (sscanf(need(), "%d,%d,%d,%d", &r.x, &r.y, &r.w, &r.h) != 4 || r.w <= 0 || r.h <= 0) return false;
            o->usable = r, o->have_usable = true;
        } else if (a == "--help" || a == "-h") {
            usage();
            exit(0);
        } else {
            fprintf(stderr, "playtest: unknown option %s\n", a.c_str());
            return false;
        }
    }
    return true;
}

// ----------------------------------------------------------------------------------------------------------- the app

enum { Q_WAITING, Q_RUNNING, Q_ENDING, Q_DONE, Q_FAILED, Q_SKIPPED };
static const char *kQState[] = { "waiting", "running", "ending", "done", "failed", "skipped" };

struct QItem {
    PtSession s;
    int state = Q_WAITING;
    std::string session_dir, log_path, command;
    int exit_code = 0;
    // the warm pool (Smash 4, Ultimate): this item's `smdev verify --warm`, started ahead of its turn (docs/PLAYTEST.md "Warm pool")
    int pool = PT_POOL_NONE, slot = -1;
    pid_t warm_pid = 0;
    FILE *warm_out = nullptr;
    std::string warm_partial;
    double warm_started = 0, ready_after = 0;
    bool go_pending = false;   // the current item's smdev was started --warm: SIGUSR1 once its handler is in (its first line)
    // its pooled Eden's boot as emu_match tells it (emu_match.out in the smdev's pool folder), for the progress shown
    PtParkProgress prog{};
    double boot_t0 = 0, prog_read = 0;   // (boot_t0: the launcher's clock when the boot began; a retry restarts it)
    bool fell_back = false;              // started again after its pooled boot failed twice (once only)
    std::string prog_said;               // (headless runs: the progress last printed)
};

struct App {
    Opts o;
    Manifest *man = nullptr;
    std::vector<int> fighters[PT_GAMES];   // manifest indices offered per game
    PtSession base;
    char fighter_filter[64] = "";
    bool queue_games[PT_GAMES] = {};
    PtLayout layout{};
    PtRect usable{};
    bool arrange = true;
    char rot_buf[240] = "";
    char opp_buf[48] = "", opps_buf[160] = "", stage_buf[48] = "", note_buf[96] = "";
    int our_side = 0;   // 0 cross-game testbed, 1 solo
    // the run
    std::vector<QItem> queue;
    int cur = -1;               // the running item
    pid_t pid = 0;
    double started = 0, end_sent = 0;
    FILE *out = nullptr;        // the child's output (its log file)
    std::vector<std::string> out_lines;
    std::string out_partial;
    FILE *rlog = nullptr;       // the session's router.jsonl
    std::string rlog_partial;
    std::vector<PtMarker> markers;
    int ctl_fd = -1;
    double last_poll = 0, last_reply = 0;
    PtRouterStatus st{};
    std::string last_cmd_reply;
    bool auto_next = false;
    double next_at = 0;
    bool quitting = false;
    bool marked_once = false;
    // the warm pool
    bool pool = false;
    bool pool_reverse = false;   // the pool goes up the list from the chosen fighter (the ones before it, nearest first)
    int pool_depth[PT_GAMES] = { 0, 0, 0, PT_POOL_DEPTH_SM4SH, PT_POOL_DEPTH };   // (the items kept warm ahead, per pool game)
    bool next_pending = false;   // Next fighter: start the next item as soon as the current session has ended
    bool restart_cur = false;    // the current session's pooled boot failed twice: once it has ended, the item starts again
    int next_sent_for = -1;      // (--next-after: the session it was pressed for)
    double go_sent = 0;
    std::vector<pid_t> stopping;   // warm smdevs told to stop that no item holds any more (a queue replaced, an item restarted)
    // the pool slots' one-time warm-up (emu_match.py --prewarm: each slot's Metal compiler cache, about a minute per slot)
    pid_t prewarm_pid = 0;
    bool prewarm_tried = false;
    std::string prewarm_log, prewarm_said;
    bool test_stopped = false;   // (--test-stop-warm: done)
};

static double now_s(void) { return (double)SDL_GetTicksNS() * 1e-9; }

static void say(const App &a, const char *fmt, ...)
{
    if (!a.o.headless && !a.o.plan) return;
    va_list ap;
    va_start(ap, fmt);
    fputs("playtest: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static bool load_fighters(App &a)
{
    a.man = (Manifest *)calloc(1, sizeof *a.man);
    char path[1024], err[256];
    snprintf(path, sizeof path, "%s/fighters.toml", sm_data_dir());
    if (manifest_load(a.man, path, err, sizeof err) != 0) {
        fprintf(stderr, "playtest: %s: %s\n", path, err);
        return false;
    }
    for (int g = 0; g < PT_GAMES; g++)
        for (int i = 0; i < a.man->count; i++) {
            const ManifestFighter *f = &a.man->f[i];
            if (f->playable && f->kind[g][0] && f->status[g] != MSTATUS_BROKEN && !strchr(f->id, ':')) a.fighters[g].push_back(i);
        }
    return true;
}

static unsigned has_fighter_mask(const App &a, const char *id)
{
    unsigned m = 0;
    for (int g = 0; g < PT_GAMES; g++)
        for (int i : a.fighters[g])
            if (!strcmp(a.man->f[i].id, id)) m |= 1u << g;
    return m;
}

static std::string smdev_path(const App &a) { return a.o.root + "/tools/dev/smdev.py"; }

// The base session from the UI's fields
static PtSession current_session(App &a)
{
    PtSession s = a.base;
    snprintf(s.opponent, sizeof s.opponent, "%s", a.opp_buf);
    snprintf(s.opponents, sizeof s.opponents, "%s", a.opps_buf);
    snprintf(s.rotate_list, sizeof s.rotate_list, "%s", a.rot_buf);
    snprintf(s.stage, sizeof s.stage, "%s", a.stage_buf);
    s.solo = a.our_side == 1;
    s.arrange = a.arrange;
    s.layout = a.layout;
    snprintf(s.fake, sizeof s.fake, "%s", a.o.fake.c_str());
    s.headless = a.o.session_headless;
    s.no_emulator = a.o.no_emulator;
    s.no_engine = a.o.no_engine;
    s.seconds = a.o.seconds;
    s.warm = a.pool && pt_pool_game(s.game);
    if (a.o.dsu_port > 0) s.dsu_port = a.o.dsu_port;
    return s;
}

static std::vector<PtSession> plan_sessions(App &a, bool queue)
{
    PtSession s = current_session(a);
    std::vector<PtSession> out;
    unsigned games = 0;
    for (int g = 0; g < PT_GAMES; g++)
        if (a.queue_games[g]) games |= 1u << g;
    if ((!queue || !games) && a.pool && pt_pool_game(s.game)) {
        // the warm pool: the chosen fighter and the ones after it in the list (Reverse: before it, nearest first), with the same settings
        std::vector<const char *> ids;
        int start = -1;
        for (int i : a.fighters[s.game]) ids.push_back(a.man->f[i].id);
        if (a.pool_reverse) std::reverse(ids.begin(), ids.end());
        for (size_t i = 0; i < ids.size(); i++)
            if (!strcmp(ids[i], s.fighter)) start = (int)i;
        if (start < 0) {
            out.push_back(s);
            return out;
        }
        int max = a.o.fighters > 0 ? a.o.fighters : (int)ids.size();
        std::vector<PtSession> q((size_t)max);
        int n = pt_fighter_queue(&s, ids.data(), (int)ids.size(), start, q.data(), max);
        out.assign(q.begin(), q.begin() + n);
        return out;
    }
    if (!queue || !games) {
        out.push_back(s);
        return out;
    }
    PtSession q[PT_GAMES];
    int n = pt_queue(&s, games, has_fighter_mask(a, s.fighter), q, PT_GAMES);
    for (int k = 0; k < n; k++) q[k].warm = a.pool && pt_pool_game(q[k].game);
    out.assign(q, q + n);
    return out;
}

static std::string command_line(const App &a, const PtSession &s)
{
    PtArgv v;
    if (!pt_session_argv(&s, a.o.python.c_str(), smdev_path(a).c_str(), &v)) return "(no fighter chosen)";
    char buf[4096];
    pt_argv_join(&v, buf, sizeof buf);
    return buf;
}

// ------------------------------------------------------------------------------------------------- the router, live

static void router_send(App &a, const char *text)
{
    if (a.ctl_fd < 0 || a.cur < 0) return;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons((uint16_t)pt_control_port(&a.queue[a.cur].s));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(a.ctl_fd, text, strlen(text), 0, (sockaddr *)&to, sizeof to);
}

static void router_poll(App &a)
{
    if (a.ctl_fd < 0) return;
    double t = now_s();
    if (a.cur >= 0 && a.queue[a.cur].state == Q_RUNNING && t - a.last_poll > 0.5) {
        router_send(a, "status");
        a.last_poll = t;
    }
    char buf[700];
    for (;;) {
        ssize_t n = recv(a.ctl_fd, buf, sizeof buf - 1, 0);
        if (n <= 0) break;
        buf[n] = 0;
        PtRouterStatus st;
        if (pt_parse_status(buf, &st)) {
            bool changed = !a.st.ok || strcmp(st.mode, a.st.mode) || strcmp(st.adapter, a.st.adapter) || st.markers != a.st.markers ||
                           st.engine_clients != a.st.engine_clients || st.dsu_clients != a.st.dsu_clients ||
                           st.n64_clients != a.st.n64_clients || strcmp(st.speed, a.st.speed) || st.paused != a.st.paused || memcmp(st.ports, a.st.ports, sizeof st.ports);
            a.st = st;
            a.last_reply = t;
            if (changed) say(a, "router: %s", buf);
        } else {
            a.last_cmd_reply = buf;
            say(a, "router reply: %s", buf);
        }
    }
}

static void tail_lines(FILE *f, std::string &partial, void (*fn)(App &, const std::string &), App &a)
{
    if (!f) return;
    char buf[4096];
    clearerr(f);
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        partial.append(buf, n);
        size_t nl;
        while ((nl = partial.find('\n')) != std::string::npos) {
            std::string line = partial.substr(0, nl);
            partial.erase(0, nl + 1);
            fn(a, line);
        }
    }
}

static void on_output_line(App &a, const std::string &line)
{
    a.out_lines.push_back(line);
    if (a.out_lines.size() > 400) a.out_lines.erase(a.out_lines.begin(), a.out_lines.begin() + 100);
    say(a, "smdev: %s", line.c_str());
    char path[1024];
    int k = pt_parse_output_line(line.c_str(), path, sizeof path);
    if (k && a.cur >= 0) a.queue[a.cur].session_dir = path;
    if (k == 1 && a.go_sent > 0) say(a, "session %d running %.2f s after its go", a.cur + 1, now_s() - a.go_sent);
    // a session started through the pool (smdev --warm): its go once smdev's SIGUSR1 handler is in (it prints its first line then)
    int slot = -1;
    if (a.cur >= 0 && pt_parse_warm_line(line.c_str(), &slot) == PT_POOL_BOOTING) {
        QItem &q = a.queue[a.cur];
        if (slot >= 0) q.slot = slot;
        if (q.go_pending && a.pid > 0) {
            q.go_pending = false;
            kill(a.pid, SIGUSR1);
            a.go_sent = now_s();
            say(a, "session %d: go sent (a cold start through the pool)", a.cur + 1);
        }
    }
}

static void on_router_line(App &a, const std::string &line)
{
    PtMarker m;
    if (pt_parse_marker(line.c_str(), &m)) {
        a.markers.push_back(m);
        say(a, "marker %u at %.1f s (%s, by %s)%s%s", m.n, m.t, m.mode, m.by, m.note[0] ? ": " : "", m.note);
    }
}

// ------------------------------------------------------------------------------------------------------- the session

static pid_t spawn_logged(App &a, std::vector<char *> &args, const char *logp);

// `smdev verify ...` for item q as a child in its own process group, its output into a log file; 0 if it could not start.
static pid_t spawn_smdev(App &a, QItem &q, bool warm, std::string &log_path)
{
    PtSession s = q.s;
    s.warm = warm;
    s.mute_emu = a.base.mute_emu;   // (the emulator's mute as it is now, not as it was when the item was queued)
    PtArgv v;
    if (!pt_session_argv(&s, a.o.python.c_str(), smdev_path(a).c_str(), &v)) return 0;
    mkdir("/tmp/smashengine", 0755);
    mkdir(LOG_DIR, 0755);
    char stamp[32], logp[256];
    time_t now = time(nullptr);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", localtime(&now));
    snprintf(logp, sizeof logp, LOG_DIR "/session-%s-%s-%s%s.log", stamp, kPtGameKeys[s.game], s.fighter, warm ? "-warm" : "");
    log_path = logp;
    std::vector<char *> args;
    for (int i = 0; i < v.n; i++) args.push_back(v.a[i]);
    args.push_back(nullptr);
    return spawn_logged(a, args, logp);
}

// args (null-terminated) as a child in its own process group, its output into the file logp; 0 if it could not start.
static pid_t spawn_logged(App &a, std::vector<char *> &args, const char *logp)
{
    // the environment: ours, Python unbuffered (the launcher reads the session's lines as they come)
    std::vector<std::string> envs;
    for (char **e = environ; *e; e++)
        if (strncmp(*e, "PYTHONUNBUFFERED=", 17)) envs.push_back(*e);
    envs.push_back("PYTHONUNBUFFERED=1");
    std::vector<char *> envp;
    for (auto &e : envs) envp.push_back((char *)e.c_str());
    envp.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, logp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP);   // its own group: a Ctrl-C at our terminal isn't its
    posix_spawnattr_setpgroup(&at, 0);
    pid_t pid = 0;
    int rc = posix_spawnp(&pid, args[0], &fa, &at, args.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (rc != 0) {
        a.out_lines.push_back(std::string("could not start ") + args[0] + ": " + strerror(rc));
        say(a, "could not start %s: %s", args[0], strerror(rc));
        return 0;
    }
    return pid;
}

static void start_item(App &a, int k)
{
    QItem &q = a.queue[k];
    q.command = command_line(a, q.s);
    bool adopt = q.warm_pid > 0 && (q.pool == PT_POOL_STARTING || q.pool == PT_POOL_BOOTING || q.pool == PT_POOL_READY);
    pid_t pid = 0;
    int was = q.pool;
    if (adopt) {   // its Eden is booted (or booting) and parked: the go, and the session runs at once
        pid = q.warm_pid;
        q.warm_pid = 0;
        if (was == PT_POOL_STARTING) {   // (its smdev hasn't said its first line yet: the go once it has, on_output_line)
            q.go_pending = true;
            a.go_sent = 0;
        } else {
            kill(pid, SIGUSR1);
            a.go_sent = now_s();
        }
    } else {
        if (q.warm_pid > 0) {   // (stopping: let it go without waiting for it, a fresh one takes its place once its slot is free)
            if (q.pool != PT_POOL_STOPPING) kill(q.warm_pid, SIGINT);
            a.stopping.push_back(q.warm_pid);
            q.warm_pid = 0;
        }
        if (q.warm_out) fclose(q.warm_out), q.warm_out = nullptr;
        q.warm_partial.clear();
        bool through_pool = a.pool && pt_pool_game(q.s.game);   // (every pool game's session runs in a pool slot)
        pid = spawn_smdev(a, q, through_pool, q.log_path);
        if (!pid) {
            q.state = Q_FAILED;
            return;
        }
        q.go_pending = through_pool;
        a.go_sent = 0;
        q.prog = PtParkProgress{};
        q.boot_t0 = now_s();
    }
    a.cur = k;
    a.pid = pid;
    q.state = Q_RUNNING;
    a.started = now_s();
    a.end_sent = 0;
    if (a.out) fclose(a.out), a.out = nullptr;
    a.out_lines.clear();
    if (adopt && q.warm_out) {   // (its output so far was the pool's; the session's lines follow)
        a.out = q.warm_out;
        q.warm_out = nullptr;
        a.out_partial = q.warm_partial;
    } else {
        a.out = fopen(q.log_path.c_str(), "r");
        a.out_partial.clear();
    }
    a.markers.clear();
    a.marked_once = false;
    if (a.rlog) fclose(a.rlog), a.rlog = nullptr;
    a.rlog_partial.clear();
    a.st = PtRouterStatus{};
    say(a, "session %d/%d started (pid %d)%s: %s", k + 1, (int)a.queue.size(), (int)pid,
        adopt ? (was == PT_POOL_READY ? " from the pool (ready)" : " from the pool (still booting)")
              : q.go_pending ? " through the pool (cold)" : "",
        q.command.c_str());
    if (adopt || q.go_pending) q.pool = PT_POOL_IN_USE;
}

// Item q's pooled boot as its emu_match tells it (emu_match.out in the folder of the smdev `pid`), read twice a second.
static void read_progress(QItem &q, pid_t pid)
{
    double t = now_s();
    if (pid <= 0 || t - q.prog_read < 0.5) return;
    q.prog_read = t;
    char path[128];
    snprintf(path, sizeof path, "/tmp/smashengine/edenpool/%d/emu_match.out", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f) return;
    std::string text;
    char buf[4096];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, got);
    fclose(f);
    int retries = q.prog.retries;
    pt_parse_park_out(text.c_str(), &q.prog);
    if (q.prog.retries != retries) q.boot_t0 = t;   // (the boot was killed and launched again: its clock starts over)
}

static std::string progress_text(const QItem &q)
{
    char d[160];
    pt_park_describe(&q.prog, now_s() - q.boot_t0, d, sizeof d);
    return d;
}

// The current session's pooled emulator still booting (Next fighter took it before it was ready, or a cold start through the
// pool). A boot that says nothing for five minutes no longer counts (emu_match's own watch gives up long before).
static bool cur_booting(const App &a)
{
    if (a.cur < 0) return false;
    const QItem &q = a.queue[a.cur];
    if (q.state != Q_RUNNING || q.pool != PT_POOL_IN_USE || now_s() - q.boot_t0 > 300) return false;
    return !q.prog.started && !q.prog.ready && !q.prog.failed;
}

// The pool slots' one-time warm-up: `emu_match.py ultimate --prewarm` boots each pool slot whose Metal compiler cache is cold
// until its pipelines are built (about a minute per slot, once), so no session waits for it. Started when the pool is turned
// on (windowed sessions only), before a fighter is picked; stopped when a queue starts.
static void prewarm_start(App &a)
{
    if (a.prewarm_tried || a.o.session_headless || a.o.no_emulator || a.o.plan || !a.pool || !a.fighters[PT_ULTIMATE].size()) return;
    if (a.cur >= 0 && a.queue[a.cur].state <= Q_ENDING) return;
    a.prewarm_tried = true;
    std::string emu_match = a.o.root + "/tools/emu_match.py";
    char win[64];
    snprintf(win, sizeof win, "%d,%d,%d,%d", a.layout.emu.x, a.layout.emu.y, a.layout.emu.w, a.layout.emu.h);
    std::vector<std::string> argv = { a.o.python, emu_match, "ultimate", "--prewarm" };
    if (a.arrange) argv.insert(argv.end(), { "--window", win });
    std::vector<char *> args;
    for (auto &s : argv) args.push_back((char *)s.c_str());
    args.push_back(nullptr);
    char stamp[32], logp[256];
    time_t now = time(nullptr);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", localtime(&now));
    mkdir("/tmp/smashengine", 0755);
    mkdir(LOG_DIR, 0755);
    snprintf(logp, sizeof logp, LOG_DIR "/prewarm-%s.log", stamp);
    a.prewarm_log = logp;
    a.prewarm_pid = spawn_logged(a, args, logp);
    say(a, "pool: prewarm started (pid %d, log %s)", (int)a.prewarm_pid, logp);
}

static void prewarm_stop(App &a)
{
    if (a.prewarm_pid <= 0) return;
    kill(a.prewarm_pid, SIGINT);   // (it ends the boot under way: that Eden by its pid, the slot freed)
    a.stopping.push_back(a.prewarm_pid);
    a.prewarm_pid = 0;
    a.prewarm_said = "stopped (a slot left cold warms up on its first boot, about a minute longer)";
    say(a, "pool: prewarm stopped");
}

static void prewarm_tick(App &a)
{
    if (a.pool && !a.prewarm_tried && !a.quitting) prewarm_start(a);
    if (!a.pool && a.prewarm_pid > 0) prewarm_stop(a);
    if (a.prewarm_pid <= 0) return;
    int status = 0;
    bool done = waitpid(a.prewarm_pid, &status, WNOHANG) == a.prewarm_pid;
    FILE *f = fopen(a.prewarm_log.c_str(), "r");   // (its last "prewarm:" line, for the window)
    if (f) {
        char line[512];
        while (fgets(line, sizeof line, f)) {
            const char *m = strstr(line, "prewarm: ");
            if (!m) continue;
            std::string s = m + 9;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (s != a.prewarm_said) say(a, "pool: prewarm: %s", s.c_str());
            a.prewarm_said = s;
        }
        fclose(f);
    }
    if (done) {
        a.prewarm_pid = 0;
        say(a, "pool: prewarm done (exit %d)", WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
    }
}

// The warm pool, once a frame: each queued item's warm smdev (its lines, its exit, its boot's progress), the stopped ones
// reaped, and the items in the window (the pool depth after the current one) started one boot at a time, those out of it
// stopped (docs/PLAYTEST.md "Warm pool").
static void pool_tick(App &a)
{
    prewarm_tick(a);
    for (size_t k = 0; k < a.stopping.size();) {   // (told to stop, held by no item: reaped as they end)
        if (waitpid(a.stopping[k], nullptr, WNOHANG) != 0) a.stopping.erase(a.stopping.begin() + (long)k);
        else k++;
    }
    int n = (int)a.queue.size();
    if (!n) return;
    if (a.cur >= 0 && a.queue[a.cur].pool == PT_POOL_IN_USE && a.queue[a.cur].state <= Q_ENDING) {
        QItem &q = a.queue[a.cur];
        read_progress(q, a.pid);
        char said[64];
        snprintf(said, sizeof said, "%s/%d/%d/%d/%d", q.prog.step, q.prog.retries, q.prog.ready, q.prog.started, q.prog.failed);
        if (q.prog.launched && q.prog_said != said) {
            q.prog_said = said;
            say(a, "session %d: emulator %s", a.cur + 1, progress_text(q).c_str());
        }
    }
    std::vector<PtPoolItem> items((size_t)n);
    for (int i = 0; i < n; i++) items[i] = PtPoolItem{ a.queue[i].s.game, a.queue[i].state == Q_WAITING, a.queue[i].pool };
    std::unique_ptr<bool[]> w(new bool[(size_t)n]);
    int depth = a.pool && !a.quitting ? pt_pool_depth_for(items.data(), n, a.cur, a.pool_depth) : 0;
    pt_pool_want(items.data(), n, a.cur, depth, w.get());
    int live = 0;
    for (int i = 0; i < n; i++) {
        QItem &q = a.queue[i];
        if (i == a.cur && q.state != Q_WAITING) continue;
        if (q.warm_out) {
            char buf[4096];
            size_t got;
            clearerr(q.warm_out);
            while ((got = fread(buf, 1, sizeof buf, q.warm_out)) > 0) {
                q.warm_partial.append(buf, got);
                size_t nl;
                while ((nl = q.warm_partial.find('\n')) != std::string::npos) {
                    std::string line = q.warm_partial.substr(0, nl);
                    q.warm_partial.erase(0, nl + 1);
                    int slot = -1, st = pt_parse_warm_line(line.c_str(), &slot);
                    if (slot >= 0) q.slot = slot;
                    if (st < 0 || q.pool == PT_POOL_STOPPING) continue;
                    if (st == PT_POOL_READY) q.ready_after = now_s() - q.warm_started;
                    if (st != q.pool && st == PT_POOL_READY)
                        say(a, "pool: %d %s %s: ready after %.1f s", i + 1, kPtGameKeys[q.s.game], q.s.fighter, q.ready_after);
                    else if (st != q.pool)
                        say(a, "pool: %d %s %s: %s", i + 1, kPtGameKeys[q.s.game], q.s.fighter, kPtPoolNames[st]);
                    q.pool = st;
                }
            }
        }
        if (q.warm_pid > 0) {
            read_progress(q, q.warm_pid);
            char said[64];
            snprintf(said, sizeof said, "%s/%d/%d/%d", q.prog.step, q.prog.retries, q.prog.ready, q.prog.failed);
            if (q.prog.launched && q.prog_said != said) {
                q.prog_said = said;
                say(a, "pool: %d %s %s: %s", i + 1, kPtGameKeys[q.s.game], q.s.fighter, progress_text(q).c_str());
            }
            if (a.o.test_stop_warm > 0 && !a.test_stopped && (q.pool == PT_POOL_STARTING || q.pool == PT_POOL_BOOTING) &&
                !q.prog.launched && now_s() - q.warm_started >= a.o.test_stop_warm) {
                a.test_stopped = true;   // (as a replaced queue or Stop would, before its Eden boots; it stays wanted)
                kill(q.warm_pid, SIGINT);
                q.pool = PT_POOL_STOPPING;
                say(a, "pool: %d %s %s: stopping (--test-stop-warm, before its boot)", i + 1, kPtGameKeys[q.s.game], q.s.fighter);
            }
            int status = 0;
            if (waitpid(q.warm_pid, &status, WNOHANG) == q.warm_pid) {
                q.warm_pid = 0;
                if (q.warm_out) fclose(q.warm_out), q.warm_out = nullptr;
                int was = q.pool;
                q.pool = was == PT_POOL_STOPPING || was == PT_POOL_NONE ? PT_POOL_NONE : PT_POOL_FAILED;
                say(a, "pool: %d %s %s: %s (exit %d)", i + 1, kPtGameKeys[q.s.game], q.s.fighter,
                    q.pool == PT_POOL_NONE ? "stopped" : "failed", WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
            } else {
                live++;
            }
        }
    }
    // one boot at a time (the session's own first), none while the warm-up or a stopped one still holds a slot
    bool may = pt_pool_may_start(items.data(), n, cur_booting(a), (int)a.stopping.size() + (a.prewarm_pid > 0));
    for (int i = 0; i < n; i++) {
        QItem &q = a.queue[i];
        if (i == a.cur && q.state != Q_WAITING) continue;
        if (!w[i] && q.warm_pid > 0 && q.pool != PT_POOL_STOPPING) {
            kill(q.warm_pid, SIGINT);   // (smdev stops its emulator side: Eden by its pid, the slot freed)
            q.pool = PT_POOL_STOPPING;
            say(a, "pool: %d %s %s: stopping (out of the window)", i + 1, kPtGameKeys[q.s.game], q.s.fighter);
        } else if (w[i] && q.pool == PT_POOL_NONE && q.warm_pid == 0 && live < depth && may) {
            pid_t pid = spawn_smdev(a, q, true, q.log_path);
            if (!pid) {
                q.pool = PT_POOL_FAILED;
                continue;
            }
            q.warm_pid = pid;
            q.warm_out = fopen(q.log_path.c_str(), "r");
            q.warm_partial.clear();
            q.warm_started = q.boot_t0 = now_s();
            q.prog = PtParkProgress{};
            q.prog_read = 0;
            q.ready_after = 0;
            q.pool = PT_POOL_STARTING;
            live++;
            may = false;
            say(a, "pool: %d %s %s: starting (pid %d)", i + 1, kPtGameKeys[q.s.game], q.s.fighter, (int)pid);
        }
    }
}

static bool pool_busy(const App &a)
{
    if (a.prewarm_pid > 0 || !a.stopping.empty()) return true;
    for (auto &q : a.queue)
        if (q.warm_pid > 0) return true;
    return false;
}

static void start_queue(App &a, std::vector<PtSession> sessions)
{
    if (a.cur >= 0 && a.queue[a.cur].state <= Q_ENDING) return;
    prewarm_stop(a);
    // The queue before may still hold warm items: one with the same command carries over (its Eden stays booted, so starting
    // the same fighters again goes from the pool); the rest are stopped and reaped (never left running, holding a slot).
    std::vector<QItem> old;
    old.swap(a.queue);
    for (auto &s : sessions) {
        QItem q;
        q.s = s;
        q.command = command_line(a, s);
        for (auto &o : old) {
            if (o.warm_pid <= 0 || o.pool == PT_POOL_STOPPING || o.state != Q_WAITING || o.command != q.command) continue;
            q.pool = o.pool, q.slot = o.slot, q.warm_pid = o.warm_pid, q.warm_out = o.warm_out;
            q.warm_partial = o.warm_partial, q.warm_started = o.warm_started, q.ready_after = o.ready_after;
            q.prog = o.prog, q.boot_t0 = o.boot_t0, q.log_path = o.log_path;
            o.warm_pid = 0, o.warm_out = nullptr;
            say(a, "pool: %s %s carried over to the new queue (%s)", kPtGameKeys[q.s.game], q.s.fighter, kPtPoolNames[q.pool]);
            break;
        }
        a.queue.push_back(q);
    }
    for (auto &o : old) {
        if (o.warm_out) fclose(o.warm_out), o.warm_out = nullptr;
        if (o.warm_pid <= 0) continue;
        if (o.pool != PT_POOL_STOPPING) kill(o.warm_pid, SIGINT);
        a.stopping.push_back(o.warm_pid);
        say(a, "pool: %s %s stopped (not in the new queue)", kPtGameKeys[o.s.game], o.s.fighter);
    }
    a.cur = -1;
    if (!a.queue.empty()) start_item(a, 0);
}


static void end_session(App &a)
{
    if (a.cur < 0 || a.queue[a.cur].state != Q_RUNNING || a.pid <= 0) return;
    kill(a.pid, SIGINT);   // smdev's own ending: our app and the emulator, the router (only its own), session.json
    a.queue[a.cur].state = Q_ENDING;
    a.end_sent = now_s();
    say(a, "end session: interrupt sent to smdev (pid %d)", (int)a.pid);
}

static int next_waiting(const App &a)
{
    for (int i = a.cur + 1; i < (int)a.queue.size(); i++)
        if (a.queue[i].state == Q_WAITING) return i;
    return -1;
}

// Next fighter: the session ends as End session ends it, and the next waiting item starts the moment it has (from the pool
// when it is warm); between sessions it starts at once.
static void next_fighter(App &a)
{
    int nxt = next_waiting(a);
    if (nxt < 0) return;
    if (a.cur >= 0 && a.queue[a.cur].state == Q_RUNNING) {
        a.next_pending = true;
        end_session(a);
    } else if (a.cur >= 0 && a.queue[a.cur].state == Q_ENDING) {
        a.next_pending = true;
    } else {
        for (int i = a.cur + 1; i < nxt; i++) a.queue[i].state = Q_SKIPPED;
        a.next_at = 0;
        start_item(a, nxt);
    }
}

static void open_path(const std::string &p)
{
#ifdef __APPLE__
    const char *opener = "open";
#else
    const char *opener = "xdg-open";
#endif
    char *args[] = { (char *)opener, (char *)p.c_str(), nullptr };
    pid_t pid;
    if (posix_spawnp(&pid, opener, nullptr, nullptr, args, environ) == 0) waitpid(pid, nullptr, WNOHANG);
}

static void session_tick(App &a)
{
    if (a.cur < 0) return;
    QItem &q = a.queue[a.cur];
    tail_lines(a.out, a.out_partial, on_output_line, a);
    if (!a.rlog && !q.session_dir.empty()) a.rlog = fopen((q.session_dir + "/router.jsonl").c_str(), "r");
    tail_lines(a.rlog, a.rlog_partial, on_router_line, a);
    router_poll(a);
    double t = now_s() - a.started;
    if (q.state == Q_RUNNING && a.o.mark_after > 0 && !a.marked_once && t >= a.o.mark_after && a.st.ok) {
        router_send(a, "mark from the launcher");
        a.marked_once = true;
    }
    // (tests: --end-after ends a session that has no Next fighter coming; --next-after presses Next fighter, once the next item
    // is warm if it is booting in the pool, at most two minutes later)
    int nw = a.o.next_after > 0 ? next_waiting(a) : -1;
    if (q.state == Q_RUNNING && a.o.end_after > 0 && t >= a.o.end_after && nw < 0) end_session(a);
    if (q.state == Q_RUNNING && nw >= 0 && t >= a.o.next_after && a.next_sent_for != a.cur) {
        int np = a.queue[nw].pool;
        if ((np != PT_POOL_STARTING && np != PT_POOL_BOOTING) || a.o.next_early || t >= a.o.next_after + 120) {
            a.next_sent_for = a.cur;
            say(a, "next fighter (--next-after; the next is %s)", np == PT_POOL_NONE ? "not pooled" : kPtPoolNames[np]);
            next_fighter(a);
        }
    }
    // the session's pooled emulator failed to boot twice (emu_match killed and relaunched it once): the session is ended and
    // the item started again from scratch (a new smdev, a new boot through the pool), once, so a boot never hangs a session
    if (q.state == Q_RUNNING && q.pool == PT_POOL_IN_USE && q.prog.failed && !q.fell_back) {
        q.fell_back = true;
        a.restart_cur = true;
        say(a, "session %d: its emulator's boot failed twice; starting it again", a.cur + 1);
        end_session(a);
    }
    if (q.state != Q_RUNNING && q.state != Q_ENDING) return;
    int status = 0;
    pid_t r = waitpid(a.pid, &status, WNOHANG);
    if (r != a.pid) return;
    tail_lines(a.out, a.out_partial, on_output_line, a);
    if (a.rlog) tail_lines(a.rlog, a.rlog_partial, on_router_line, a);
    q.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    q.state = q.exit_code == 0 ? Q_DONE : Q_FAILED;
    a.pid = 0;
    if (a.out) fclose(a.out), a.out = nullptr;
    say(a, "session %d %s (exit %d) in %.1f s since End; folder %s", a.cur + 1, kQState[q.state], q.exit_code,
        a.end_sent > 0 ? now_s() - a.end_sent : 0.0, q.session_dir.empty() ? "(none)" : q.session_dir.c_str());
    if (a.restart_cur && !a.quitting && !a.next_pending) {
        a.restart_cur = false;
        q.state = Q_WAITING;
        q.pool = PT_POOL_NONE;
        start_item(a, a.cur);
        return;
    }
    a.restart_cur = false;
    if (a.next_pending && !a.quitting) {   // (Next fighter: at once)
        a.next_pending = false;
        int nxt = next_waiting(a);
        if (nxt >= 0) {
            for (int i = a.cur + 1; i < nxt; i++) a.queue[i].state = Q_SKIPPED;
            start_item(a, nxt);
        }
        return;
    }
    if (a.cur + 1 < (int)a.queue.size() && a.auto_next && !a.quitting) a.next_at = now_s() + (a.o.headless ? 0.5 : 5.0);
}

static bool queue_finished(const App &a)
{
    if (a.queue.empty()) return true;
    for (auto &q : a.queue)
        if (q.state == Q_WAITING || q.state == Q_RUNNING || q.state == Q_ENDING) return false;
    return true;
}

// -------------------------------------------------------------------------------------------------------------- UI

static void help_marker(const char *text)
{
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0F);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static void ui_setup(App &a, bool busy)
{
    ImGui::BeginDisabled(busy);
    ImGui::SeparatorText("Session");
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("Game", kPtGameNames[a.base.game])) {
        for (int g = 0; g < PT_GAMES; g++)
            if (ImGui::Selectable(kPtGameNames[g], a.base.game == g)) a.base.game = g;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("emulator: %s", kPtEmulators[a.base.game]);
    // the fighter: a searchable list of the game's fighters
    ImGui::SetNextItemWidth(220);
    ImGui::InputTextWithHint("##filter", "search fighters", a.fighter_filter, sizeof a.fighter_filter);
    ImGui::SameLine();
    unsigned has = has_fighter_mask(a, a.base.fighter);
    if (a.base.fighter[0])
        ImGui::Text("Fighter: %s%s", a.base.fighter, has & (1u << a.base.game) ? "" : "  (not in this game)");
    else
        ImGui::TextDisabled("Fighter: pick one");
    if (ImGui::BeginListBox("##fighters", ImVec2(-FLT_MIN, 6.5F * ImGui::GetTextLineHeightWithSpacing()))) {
        for (int i : a.fighters[a.base.game]) {
            const ManifestFighter *f = &a.man->f[i];
            char label[160];
            const char *stn = f->status[a.base.game] ? kManifestStatusNames[f->status[a.base.game]] : "";
            snprintf(label, sizeof label, "%s  (%s)%s%s", f->name, f->id, stn[0] ? "  " : "", stn);
            if (a.fighter_filter[0] && !SDL_strcasestr(label, a.fighter_filter)) continue;
            if (ImGui::Selectable(label, !strcmp(a.base.fighter, f->id))) snprintf(a.base.fighter, sizeof a.base.fighter, "%s", f->id);
        }
        ImGui::EndListBox();
    }
    // the two sides
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("Emulator opponent", "fox", a.opp_buf, sizeof a.opp_buf);
    if (a.base.game <= PT_BRAWL) {
        ImGui::SameLine();
        int lvl = a.base.emu_cpu < 0 ? 3 : a.base.emu_cpu;
        ImGui::SetNextItemWidth(110);
        ImGui::BeginDisabled(a.base.human2);
        if (ImGui::SliderInt("CPU level", &lvl, 0, 9)) a.base.emu_cpu = lvl;
        ImGui::EndDisabled();
        help_marker("The emulator's opponent is a CPU of this level; 0 makes it a second player on the router's pad 2 "
                    "(so does \"P2 is pad 2\"). Melee's stands still until toggled like our app's P2 (L + R + Z, then B; "
                    "\"CPUs fighting\": from the start). Smash 4's route always makes it a CPU; Ultimate's does unless \"P2 is pad 2\".");
    }
    ImGui::RadioButton("Cross-game testbed", &a.our_side, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Solo (1v1)", &a.our_side, 1);
    help_marker("Our app: your fighter plus three well-ported fighters of three other games (drawn from the session's "
                "seed, or the list below), or a 1v1 against the list's first / the emulator's opponent.");
    ImGui::Checkbox("CPUs fighting", &a.base.bots_on);
    help_marker("Our side's other fighters are CPUs (the app's bot), and Melee's emulator opponent. Unticked they stand "
                "until you toggle one: hold L + R (clicked) + Z, then B / X / Y (P2 / P3 / P4; B the emulator's CPU too) or "
                "A (all) for 0.5 s, or the CPU buttons while a session runs.");
    ImGui::SameLine();
    ImGui::Checkbox("Dummies", &a.base.dummies);
    help_marker("Our side's other fighters stand still with no CPU at all (nothing to toggle).");
    ImGui::SameLine();
    ImGui::Checkbox("P2 is pad 2", &a.base.human2);
    help_marker("Player 2 is the router's pad 2 (a second controller) on both sides: our app's P2 is no bot and the "
                "emulator's P2 no CPU.");
    ImGui::Checkbox("Rotate opponents", &a.base.rotate);
    help_marker("P2-P4 are the next three of the list (the game's roster, or the list below), and the same combo / key moves to "
                "the next three: hold L + R (clicked) + Z and the C-stick up-right (previous: up-left), or Shift+F8 / Ctrl+F8 in our "
                "app. Both sides restart their match with them (a Kirby session tries every copy). They stand still unless "
                "\"Rotate as CPUs\". No tick lock.");
    ImGui::SameLine();
    ImGui::Checkbox("Rotate as CPUs", &a.base.rotate_cpus);
    ImGui::SetNextItemWidth(260);
    ImGui::InputTextWithHint("Rotate list", "the game's roster: melee:fox,melee:falco,...", a.rot_buf, sizeof a.rot_buf);
    ImGui::SetNextItemWidth(260);
    ImGui::InputTextWithHint("Our opponents", "drawn: ssb64:pikachu,brawl:fox,...", a.opps_buf, sizeof a.opps_buf);
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("Stage", "the game's default", a.stage_buf, sizeof a.stage_buf);
    ImGui::Text("Pads go first to");
    ImGui::SameLine();
    ImGui::RadioButton("the emulator", &a.base.start, 0);
    ImGui::SameLine();
    ImGui::RadioButton("our app", &a.base.start, 1);
    ImGui::SameLine();
    ImGui::RadioButton("both", &a.base.start, 2);
    ImGui::Checkbox("Emulator starts muted", &a.base.mute_emu);
    help_marker("Each session starts with the emulator's sound off (smdev --mute emu); our app stays audible. Toggling the Emulator "
                "sound during a session (its button, Cycle or the pad combo) carries over to the next sessions too.");
    ImGui::Checkbox("Record our side", &a.base.record);
    help_marker("Our app records the session (engine.smr in the session folder) so `smdev verify --replay SESSION --marker "
                "N` replays it exactly. Off: no recording; the markers and both sides' pads are logged either way "
                "(router.jsonl).");
    ImGui::SameLine();
    ImGui::Checkbox("Arrange windows", &a.arrange);
    help_marker("Our app top-left, the emulator bottom-left (each half the screen's height, 16:9), this launcher on the "
                "right. Set through our app's --window-pos and each emulator's own settings copy; no permission needed.");
    if (a.arrange) {
        ImGui::SameLine();
        ImGui::TextDisabled("app %d,%d %dx%d | emulator %d,%d %dx%d", a.layout.engine.x, a.layout.engine.y, a.layout.engine.w,
                            a.layout.engine.h, a.layout.emu.x, a.layout.emu.y, a.layout.emu.w, a.layout.emu.h);
    }
    // the queue
    ImGui::SeparatorText("Queue (one fighter, several games)");
    for (int g = 0; g < PT_GAMES; g++) {
        if (g) ImGui::SameLine();
        bool in = (has >> g) & 1u;
        ImGui::BeginDisabled(!in);
        bool v = a.queue_games[g] && in;
        if (ImGui::Checkbox(kPtGameKeys[g], &v)) a.queue_games[g] = v;
        ImGui::EndDisabled();
    }
    if (ImGui::SmallButton("every game")) {
        for (int g = 0; g < PT_GAMES; g++) a.queue_games[g] = (has >> g) & 1u;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("none")) {
        for (int g = 0; g < PT_GAMES; g++) a.queue_games[g] = false;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Start the next by itself", &a.auto_next);
    ImGui::Checkbox("Warm pool (Smash 4, Ultimate)", &a.pool);
    help_marker("Smash 4 and Ultimate: Start session queues the chosen fighter and the ones after it in the list, with these "
                "settings, and keeps the next ones booted ahead of time (each Cemu or Eden in a pool slot, waiting at the match's "
                "start, its window invisible and its sound off until its turn), so Next fighter starts the next session at once. "
                "\"ahead\" is per game: Ultimate 2, Smash 4 1 by default (a parked Cemu holds about 1.6 GB). Turning it on warms "
                "up any Ultimate pool slot that has never booted (about a minute per slot, once). docs/PLAYTEST.md \"Warm pool\".");
    if (a.pool) {
        ImGui::SameLine();
        ImGui::Checkbox("Reverse", &a.pool_reverse);
        help_marker("The pool goes up the list instead: the chosen fighter, then the one before it, and so on to the top.");
    }
    if (a.pool && pt_pool_game(a.base.game)) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::SliderInt("ahead", &a.pool_depth[a.base.game], 1, 2);
    }
    ImGui::EndDisabled();
    if (a.pool && (a.prewarm_pid > 0 || !a.prewarm_said.empty()))
        ImGui::TextDisabled("Pool warm-up%s: %s", a.prewarm_pid > 0 ? " (once per slot)" : "",
                            a.prewarm_said.empty() ? "starting" : a.prewarm_said.c_str());

    ImGui::Spacing();
    bool can = a.base.fighter[0] && (has & (1u << a.base.game));
    ImGui::BeginDisabled(busy || !can);
    bool pool_q = a.pool && pt_pool_game(a.base.game);
    if (ImGui::Button(pool_q ? "Start (warm pool)" : "Start session", ImVec2(150, 0))) start_queue(a, plan_sessions(a, false));
    ImGui::EndDisabled();
    std::vector<PtSession> qs = plan_sessions(a, true);
    bool any_q = false;
    for (int g = 0; g < PT_GAMES; g++) any_q |= a.queue_games[g];
    ImGui::SameLine();
    ImGui::BeginDisabled(busy || !a.base.fighter[0] || !any_q || qs.empty());
    char ql[64];
    snprintf(ql, sizeof ql, "Start queue (%d)", any_q ? (int)qs.size() : 0);
    if (ImGui::Button(ql, ImVec2(150, 0))) start_queue(a, qs);
    ImGui::EndDisabled();
    if (ImGui::TreeNode("Command")) {
        for (auto &s : (any_q ? qs : plan_sessions(a, false))) ImGui::TextWrapped("%s", command_line(a, s).c_str());
        ImGui::TreePop();
    }
}

static void ui_live(App &a)
{
    ImGui::SeparatorText("Live");
    if (a.queue.empty()) {
        ImGui::TextDisabled("No session yet.");
        return;
    }
    // (a long queue, the warm pool's fighter list: the items around the current one)
    int first = 0, last = (int)a.queue.size() - 1;
    if (a.queue.size() > 12) {
        first = a.cur - 2 > 0 ? a.cur - 2 : 0;
        last = first + 9 < last ? first + 9 : last;
    }
    if (first > 0) ImGui::TextDisabled("(%d earlier)", first);
    for (size_t k = (size_t)first; k <= (size_t)last && k < a.queue.size(); k++) {
        const QItem &q = a.queue[k];
        ImVec4 col = q.state == Q_RUNNING ? ImVec4(0.4F, 0.9F, 0.4F, 1) : q.state == Q_FAILED ? ImVec4(1, 0.45F, 0.4F, 1)
                     : q.state == Q_DONE ? ImVec4(0.7F, 0.7F, 0.7F, 1) : ImVec4(0.9F, 0.8F, 0.4F, 1);
        char pool[224] = "";
        if (q.pool != PT_POOL_NONE && q.pool < PT_POOL_STATES) {
            // (a boot under way says where it is: booting N s and its step; emu_match's own words, read_progress)
            bool boot = (q.pool == PT_POOL_STARTING || q.pool == PT_POOL_BOOTING || (q.pool == PT_POOL_IN_USE && q.state == Q_RUNNING)) &&
                        !q.prog.started && !q.prog.ready;
            std::string p = boot ? ": " + progress_text(q) : "";
            if (q.slot >= 0) snprintf(pool, sizeof pool, "  [pool: %s, slot %d%s]", kPtPoolNames[q.pool], q.slot, p.c_str());
            else snprintf(pool, sizeof pool, "  [pool: %s%s]", kPtPoolNames[q.pool], p.c_str());
        }
        ImGui::TextColored(col, "%d. %s %s: %s%s%s", (int)k + 1, kPtGameKeys[q.s.game], q.s.fighter, kQState[q.state],
                           q.state == Q_FAILED ? (q.exit_code ? " (see the output)" : "") : "", pool);
        if (!q.session_dir.empty() && q.state >= Q_DONE) {
            ImGui::SameLine();
            ImGui::PushID((int)k);
            if (ImGui::SmallButton("Open folder")) open_path(q.session_dir);
            ImGui::PopID();
        }
    }
    if (last + 1 < (int)a.queue.size()) ImGui::TextDisabled("(%d more)", (int)a.queue.size() - last - 1);
    // Next fighter: the session ends and the next starts at once (from the warm pool when it is warm); also Cmd/Ctrl+N
    int nw = next_waiting(a);
    if (nw >= 0 && a.cur >= 0) {
        const QItem &nq = a.queue[nw];
        char b[224];
        std::string st = nq.pool == PT_POOL_READY ? " (warm)"
                         : nq.pool == PT_POOL_BOOTING || nq.pool == PT_POOL_STARTING ? " (" + progress_text(nq) + ")" : "";
        snprintf(b, sizeof b, "Next fighter: %s%s##next", nq.s.fighter, st.c_str());
        ImGui::BeginDisabled(a.next_pending);
        if (ImGui::Button(b) || (!a.next_pending && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, ImGuiInputFlags_RouteGlobal))) next_fighter(a);
        ImGui::EndDisabled();
        ImGui::SameLine();
#ifdef __APPLE__
        ImGui::TextDisabled("Cmd+N");
#else
        ImGui::TextDisabled("Ctrl+N");
#endif
        help_marker("Ends this session as End session does (its folder written) and starts the next fighter of the queue at once: "
                    "from the warm pool when its emulator is ready (its window comes on screen where the emulator's goes), else "
                    "as an ordinary start. End session stops without starting the next.");
    }
    int nxt = a.cur + 1;
    if (a.cur >= 0 && a.queue[a.cur].state >= Q_DONE && nxt < (int)a.queue.size() && a.queue[nxt].state == Q_WAITING) {
        char b[96];
        snprintf(b, sizeof b, "Start next: %s %s", kPtGameKeys[a.queue[nxt].s.game], a.queue[nxt].s.fighter);
        if (ImGui::Button(b)) start_item(a, nxt);
        ImGui::SameLine();
        if (ImGui::Button("Stop the queue"))
            for (auto &q : a.queue)
                if (q.state == Q_WAITING) q.state = Q_SKIPPED;
        if (a.next_at > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("(starting in %.0f s)", a.next_at - now_s() > 0 ? a.next_at - now_s() : 0);
        }
    }
    if (a.cur < 0) return;
    QItem &q = a.queue[a.cur];
    bool live = q.state == Q_RUNNING;
    ImGui::Separator();
    ImGui::Text("Session %d: %s %s, %s, %.0f s", a.cur + 1, kPtGameKeys[q.s.game], q.s.fighter, kQState[q.state],
                live || q.state == Q_ENDING ? now_s() - a.started : 0.0);
    if (cur_booting(a))   // (Next fighter took an Eden still booting, or a cold start through the pool: where its boot is)
        ImGui::TextColored(ImVec4(1, 0.75F, 0.3F, 1), "Emulator %s; its match starts as soon as it is ready",
                           progress_text(q).c_str());
    else if (live && q.pool == PT_POOL_IN_USE && q.prog.failed)
        ImGui::TextColored(ImVec4(1, 0.45F, 0.4F, 1), "Emulator: its boot failed twice (see the output); End session, then Start next");
    // the router
    if (live && a.st.ok && now_s() - a.last_reply < 2.0) {
        const char *ad = !strcmp(a.st.source, "fake") ? "fake pad source (no adapter)"
                         : !strcmp(a.st.adapter, "open") ? "adapter: connected"
                         : !strcmp(a.st.why, "busy") ? "adapter: busy (another program holds it; the router retries every 2 s)"
                         : !strcmp(a.st.why, "missing") ? "adapter: not found (plugged in, Wii U mode?)"
                         : !strcmp(a.st.why, "refused") ? "adapter: refused the start command" : "adapter: not open yet";
        ImGui::Text("%s", ad);
        ImGui::Text("Ports:");
        for (int p = 0; p < 4; p++) {
            ImGui::SameLine();
            ImGui::TextColored(a.st.ports[p] ? ImVec4(0.4F, 0.9F, 0.4F, 1) : ImVec4(0.5F, 0.5F, 0.5F, 1), "%d", p + 1);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("  clients: app %d, N64 plugin %d, probe %d, DSU %d", a.st.engine_clients, a.st.n64_clients,
                            a.st.probe_clients, a.st.dsu_clients);
        ImGui::Text("Routing:");
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1, 0.85F, 0.3F, 1), "%s", !strcmp(a.st.mode, "engine") ? "our app" : !strcmp(a.st.mode, "emu") ? "the emulator" : "mirror (both)");
        if (ImGui::Button("Switch")) router_send(a, "switch toggle");
        ImGui::SameLine();
        if (ImGui::Button("Our app")) router_send(a, "switch engine");
        ImGui::SameLine();
        if (ImGui::Button("Emulator")) router_send(a, "switch emu");
        ImGui::SameLine();
        if (ImGui::Button("Mirror")) router_send(a, "switch mirror");
        ImGui::SetNextItemWidth(220);
        bool enter = ImGui::InputTextWithHint("##note", "marker note (optional)", a.note_buf, sizeof a.note_buf,
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Marker") || enter) {
            std::string c = std::string("mark ") + a.note_buf;
            router_send(a, c.c_str());
            a.note_buf[0] = 0;
        }
        ImGui::Text("CPUs:");
        ImGui::SameLine();
        if (ImGui::Button("P2")) router_send(a, "bot 2 toggle");
        ImGui::SameLine();
        if (ImGui::Button("P3")) router_send(a, "bot 3 toggle");
        ImGui::SameLine();
        if (ImGui::Button("P4")) router_send(a, "bot 4 toggle");
        ImGui::SameLine();
        if (ImGui::Button("All")) router_send(a, "bot all toggle");
        ImGui::SameLine();
        ImGui::TextDisabled("our app %s, emulator %s", a.st.cpus[0] ? a.st.cpus : "?", a.st.emu_cpus[0] ? a.st.emu_cpus : "?");
        if (q.s.rotate || q.s.rotate_list[0]) {   // the opponents' rotation (smdev --rotate): the next / previous three, as the pad combo does
            ImGui::Text("Opponents:");
            ImGui::SameLine();
            if (ImGui::Button("< Previous three")) router_send(a, "rotate prev");
            ImGui::SameLine();
            if (ImGui::Button("Next three >")) router_send(a, "rotate next");
            ImGui::SameLine();
            if (a.st.has_rotate) ImGui::TextDisabled("batch %+d", a.st.rotate);
            ImGui::SameLine();
            help_marker("P2-P4 move to the next (or previous) three fighters of the rotation list; our app restarts its match with them "
                        "and the emulator restarts its own (docs/PLAYTEST.md \"Rotating the opponents\"). The pad combo is L + R + Z, then "
                        "the C-stick up-right (next) or up-left (previous); Shift+F8 / Ctrl+F8 in our app.");
        }
        ImGui::Text("Position:");
        ImGui::SameLine();
        if (ImGui::Button("Place fighters")) router_send(a, "place");
        ImGui::SameLine();
        help_marker("Puts every fighter at its mark on both sides (standing, facing the centre), so the two games can be compared from the "
                    "same state. The pad combo is L + R + Z, then Start; F8 in our app.");
        ImGui::Text("Speed:");
        static const struct { const char *label, *cmd; } kSpeeds[] = { { "1x", "speed 1" }, { "0.5x", "speed 0.5" }, { "0.25x", "speed 0.25" }, { "0.125x", "speed 0.125" } };
        for (const auto &sp : kSpeeds) {
            ImGui::SameLine();
            bool cur = !a.st.paused && !strcmp(a.st.speed, sp.label);
            if (cur) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25F, 0.5F, 0.25F, 1));
            if (ImGui::Button(sp.label)) router_send(a, sp.cmd);
            if (cur) ImGui::PopStyleColor();
        }
        ImGui::SameLine();
        if (ImGui::Button(a.st.paused ? "Resume" : "Pause")) router_send(a, a.st.paused ? "resume" : "pause");
        ImGui::SameLine();
        if (ImGui::Button("Step")) router_send(a, "step");
        ImGui::SameLine();
        ImGui::TextDisabled("%s%s", a.st.speed[0] ? a.st.speed : "?", a.st.paused ? " paused" : "");
        help_marker("Both sides slow down, pause or advance one game tick together (the router holds the state). Stepping needs a pause; Step "
                    "pauses first. The pad combos: L + R + Z with the C-stick left / right (slower / faster), down (1x), up (pause); paused, "
                    "right steps. Press Place first to line both sides up: they start at different moments.");
        ImGui::Text("Sound:");
        for (int side = 0; side < 2; side++) {   // each side muted / heard, live (docs/PLAYTEST.md §2.3)
            const char *cur = side ? a.st.sound_emu : a.st.sound_engine;
            bool off = !strcmp(cur, "off");
            char label[48];
            snprintf(label, sizeof label, "%s: %s##sound%d", side ? "Emulator" : "Our app", !cur[0] ? "?" : off ? "MUTED" : "on", side);
            ImGui::SameLine();
            if (off) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55F, 0.3F, 0.05F, 1));
            if (ImGui::Button(label)) router_send(a, side ? "sound emu toggle" : "sound engine toggle");
            if (side && cur[0]) a.base.mute_emu = off;   // (the next sessions start the way the emulator is left: this button, Cycle or the pad combo)
            if (off) ImGui::PopStyleColor();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cycle")) router_send(a, "sound cycle");
        help_marker("Mute one side to hear the other's sound effects alone. Cycle: both -> the emulator alone -> our app alone -> both. "
                    "The pad combo is L + R + Z, then D-pad right; Shift+F9 / Ctrl+F9 in our app. Live for our app, Eden, Cemu and mupen64plus; "
                    "Dolphin only starts muted (--mute emu).");
        help_marker("The pad combos do the same: hold L + R (clicked) + Z, then D-pad up = switch, down = mirror, "
                    "left = a marker, right = the sound; B / X / Y = the P2 / P3 / P4 CPU on or idle (our app's, and the emulator's "
                    "P2 in Melee), A = all. F9 in our app drops a marker too.");
    } else if (live) {
        ImGui::TextDisabled("waiting for the router...");
    }
    ImGui::Text("Markers: %d", (int)a.markers.size());
    if (!a.markers.empty() && ImGui::BeginTable("markers", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit,
                                                ImVec2(0, 5.5F * ImGui::GetTextLineHeightWithSpacing()))) {
        ImGui::TableSetupColumn("#");
        ImGui::TableSetupColumn("time");
        ImGui::TableSetupColumn("live / by");
        ImGui::TableSetupColumn("note", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (auto &m : a.markers) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%u", m.n);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f s", m.t);
            ImGui::TableNextColumn();
            ImGui::Text("%s / %s", m.mode, m.by);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(m.note);
        }
        ImGui::EndTable();
    }
    if (!q.session_dir.empty()) {
        ImGui::TextDisabled("Session folder:");
        ImGui::SameLine();
        ImGui::TextWrapped("%s", q.session_dir.c_str());
        ImGui::TextDisabled("Logs: router.jsonl (both sides' pads, switches, markers), session.json (the setup; at the end the "
                            "markers and CPU changes)%s; emulator log /tmp/smashengine/emumatch/%s.log",
                            q.s.record ? ", engine.smr (our side's recording)" : "", kPtGameKeys[q.s.game]);
        if (ImGui::SmallButton("Open session folder")) open_path(q.session_dir);
    }
    ImGui::BeginDisabled(!live);
    if (ImGui::Button("End session", ImVec2(150, 0))) end_session(a);
    ImGui::EndDisabled();
    if (q.state == Q_ENDING) {
        ImGui::SameLine();
        ImGui::TextDisabled("stopping our app, the emulator and the router...");
    }
    if (ImGui::TreeNode("Output")) {
        ImGui::TextDisabled("%s", q.log_path.c_str());
        ImGui::BeginChild("out", ImVec2(0, 8 * ImGui::GetTextLineHeightWithSpacing()), ImGuiChildFlags_Borders);
        for (auto &l : a.out_lines) ImGui::TextUnformatted(l.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0F);
        ImGui::EndChild();
        ImGui::TreePop();
    }
}

static void ui_frame(App &a)
{
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("playtest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::Text("Playtest launcher");
    ImGui::SameLine();
    ImGui::TextDisabled("smdev verify, docs/PLAYTEST.md");
    bool busy = a.cur >= 0 && (a.queue[a.cur].state == Q_RUNNING || a.queue[a.cur].state == Q_ENDING);
    ui_setup(a, busy);
    ui_live(a);
    ImGui::End();
}

// ------------------------------------------------------------------------------------------------------------- main

static bool select_arg(App &a)
{
    if (a.o.select.empty()) return true;
    size_t c = a.o.select.find(':');
    int g = pt_game_parse(a.o.select.substr(0, c).c_str());
    if (g < 0 || c == std::string::npos) {
        fprintf(stderr, "playtest: --select GAME:FIGHTER (games: ssb64 melee brawl sm4sh ultimate)\n");
        return false;
    }
    a.base.game = g;
    snprintf(a.base.fighter, sizeof a.base.fighter, "%s", a.o.select.substr(c + 1).c_str());
    if (!(has_fighter_mask(a, a.base.fighter) & (1u << g))) {
        fprintf(stderr, "playtest: no fighter '%s' offered in %s (data/fighters.toml)\n", a.base.fighter, kPtGameKeys[g]);
        return false;
    }
    return true;
}

static bool queue_arg(App &a)
{
    if (a.o.queue.empty()) return true;
    std::string q = a.o.queue + ",";
    size_t s = 0, e;
    while ((e = q.find(',', s)) != std::string::npos) {
        std::string k = q.substr(s, e - s);
        s = e + 1;
        if (k.empty()) continue;
        if (k == "all") {
            for (int g = 0; g < PT_GAMES; g++) a.queue_games[g] = true;
            continue;
        }
        int g = pt_game_parse(k.c_str());
        if (g < 0) {
            fprintf(stderr, "playtest: --queue: no game '%s'\n", k.c_str());
            return false;
        }
        a.queue_games[g] = true;
    }
    return true;
}

static void write_png(const char *path, int w, int h)
{
    std::vector<unsigned char> px((size_t)w * h * 4), flip((size_t)w * h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < h; y++) memcpy(&flip[(size_t)y * w * 4], &px[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ABGR8888, flip.data(), w * 4);
    if (s && SDL_SavePNG(s, path)) fprintf(stderr, "playtest: screenshot %s (%dx%d)\n", path, w, h);
    else fprintf(stderr, "playtest: screenshot %s failed: %s\n", path, SDL_GetError());
    SDL_DestroySurface(s);
}

int main(int argc, char **argv)
{
    App a;
    pt_session_defaults(&a.base);
    a.base.fighter[0] = 0;
    if (!parse_opts(argc, argv, &a.o)) {
        usage();
        return 2;
    }
    if (!load_fighters(a) || !select_arg(a) || !queue_arg(a)) return 2;
    a.arrange = !a.o.no_arrange;
    a.auto_next = a.o.auto_next;
    a.base.record = a.o.record;
    a.pool = a.o.pool;
    a.pool_reverse = a.o.pool_reverse;
    if (a.o.pool_depth >= 0)   // (--pool-depth N: every pool game's)
        for (int g = 0; g < PT_GAMES; g++)
            if (pt_pool_game(g)) a.pool_depth[g] = a.o.pool_depth;

    if (a.o.plan) {   // the sessions' commands, no window (the layout: --usable, else a 1920x1080 display's)
        a.usable = a.o.have_usable ? a.o.usable : PtRect{ 0, 25, 1920, 1055 };
        pt_layout(a.usable, PT_TITLEBAR, &a.layout);
        bool any = false;
        for (bool g : a.queue_games) any |= g;
        for (auto &s : plan_sessions(a, any)) printf("%s\n", command_line(a, s).c_str());
        printf("layout: app %d,%d,%d,%d emulator %d,%d,%d,%d launcher %d,%d,%d,%d\n", a.layout.engine.x, a.layout.engine.y,
               a.layout.engine.w, a.layout.engine.h, a.layout.emu.x, a.layout.emu.y, a.layout.emu.w, a.layout.emu.h,
               a.layout.launcher.x, a.layout.launcher.y, a.layout.launcher.w, a.layout.launcher.h);
        return 0;
    }

    signal(SIGPIPE, SIG_IGN);
    if (a.o.headless) {
        SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
        SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "playtest: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Rect ub{ 0, 0, 1280, 800 };
    if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &ub)) SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &ub);
    a.usable = a.o.have_usable ? a.o.usable : PtRect{ ub.x, ub.y, ub.w, ub.h };
    pt_layout(a.usable, PT_TITLEBAR, &a.layout);
    say(a, "display usable %d,%d %dx%d: app %d,%d,%d,%d emulator %d,%d,%d,%d launcher %d,%d,%d,%d", a.usable.x, a.usable.y, a.usable.w,
        a.usable.h, a.layout.engine.x, a.layout.engine.y, a.layout.engine.w, a.layout.engine.h, a.layout.emu.x, a.layout.emu.y,
        a.layout.emu.w, a.layout.emu.h, a.layout.launcher.x, a.layout.launcher.y, a.layout.launcher.w, a.layout.launcher.h);

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    PtRect c = pt_content(a.layout.launcher, PT_TITLEBAR);
    if (c.w < 520) c.w = 520;
    if (c.h < 480) c.h = 480;
    SDL_PropertiesID wp = SDL_CreateProperties();
    SDL_SetStringProperty(wp, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "smashengine playtest");
    SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_X_NUMBER, c.x);
    SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_Y_NUMBER, c.y);
    SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, c.w);
    SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, c.h);
    SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
                          (Sint64)(SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (a.o.headless ? SDL_WINDOW_HIDDEN : 0)));
    SDL_Window *win = SDL_CreateWindowWithProperties(wp);
    SDL_DestroyProperties(wp);
    if (!win) {
        fprintf(stderr, "playtest: window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) {
        fprintf(stderr, "playtest: GL context: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(win, gl);
    SDL_GL_SetSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;   // stateless: no side file
    ImGui::StyleColorsDark();
    ImGui_ImplSDL3_InitForOpenGL(win, gl);
    ImGui_ImplOpenGL3_Init("#version 150");
    {
        int x = 0, y = 0;
        SDL_GetWindowPosition(win, &x, &y);
        say(a, "launcher window at %d,%d, %dx%d", x, y, c.w, c.h);
    }

    // headless: every frame into an offscreen framebuffer at the drawable's size
    GLuint fbo = 0, rb = 0;
    int pw = c.w, ph = c.h;
    if (a.o.headless) {
        float dens = SDL_GetWindowPixelDensity(win);
        if (dens <= 0) dens = 1;
        pw = (int)(c.w * dens + 0.5F), ph = (int)(c.h * dens + 0.5F);
        glGenFramebuffers(1, &fbo);
        glGenRenderbuffers(1, &rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, pw, ph);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fprintf(stderr, "playtest: offscreen framebuffer incomplete\n");
    }

    a.ctl_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (a.ctl_fd >= 0) fcntl(a.ctl_fd, F_SETFL, O_NONBLOCK);
    if (a.o.start) {
        bool any = false;
        for (bool g : a.queue_games) any |= g;
        start_queue(a, plan_sessions(a, any));
    }

    double t0 = now_s();
    bool shot_done = a.o.shot.empty(), running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                // a running session ends first (its folder written); then the launcher
                a.quitting = true;
                for (auto &q : a.queue)
                    if (q.state == Q_WAITING) q.state = Q_SKIPPED;
                end_session(a);
                prewarm_stop(a);
            }
        }
        session_tick(a);
        pool_tick(a);
        if (a.next_at > 0 && now_s() >= a.next_at) {
            a.next_at = 0;
            int nxt = a.cur + 1;
            if (nxt < (int)a.queue.size() && a.queue[nxt].state == Q_WAITING) start_item(a, nxt);
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (a.o.headless) {   // (a hidden window may report no drawable)
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = ImVec2((float)c.w, (float)c.h);
            io.DisplayFramebufferScale = ImVec2((float)pw / c.w, (float)ph / c.h);
        }
        ImGui::NewFrame();
        ui_frame(a);
        ImGui::Render();
        int dw = pw, dh = ph;
        if (!a.o.headless) SDL_GetWindowSizeInPixels(win, &dw, &dh);
        glViewport(0, 0, dw, dh);
        glClearColor(0.09F, 0.09F, 0.11F, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!shot_done && now_s() - t0 >= a.o.shot_after) {
            write_png(a.o.shot.c_str(), dw, dh);
            shot_done = true;
        }
        if (a.o.headless) SDL_Delay(16);
        else SDL_GL_SwapWindow(win);
        bool idle = a.cur < 0 || queue_finished(a);
        if (a.quitting && (a.cur < 0 || a.queue[a.cur].state >= Q_DONE) && !pool_busy(a)) running = false;   // (the pool stopped too)
        if (a.o.headless && shot_done && !a.o.start) running = false;
        if (a.o.exit_when_done && a.o.start && shot_done && idle && a.next_at == 0 && !pool_busy(a)) running = false;
    }
    if (a.o.headless) {
        for (auto &q : a.queue)
            fprintf(stderr, "playtest: queue %s %s: %s (exit %d), session %s\n", kPtGameKeys[q.s.game], q.s.fighter,
                    kQState[q.state], q.exit_code, q.session_dir.empty() ? "-" : q.session_dir.c_str());
    }
    if (fbo) glDeleteFramebuffers(1, &fbo), glDeleteRenderbuffers(1, &rb);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(win);
    SDL_Quit();
    if (a.ctl_fd >= 0) close(a.ctl_fd);
    int rc = 0;
    for (auto &q : a.queue) rc |= q.state == Q_FAILED;
    return rc;
}
