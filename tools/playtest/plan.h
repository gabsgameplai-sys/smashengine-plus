// plan.h — the playtest launcher's logic without a window (tools/playtest, docs/PLAYTEST.md §9).
//
// The launcher (playtest.cpp, Dear ImGui) is a front for `smdev verify`: a session is one `smdev verify GAME FIGHTER ...`
// child, so the router, the emulator and our app start and stop, and the session folder is written, through the one
// code path the command line uses. Everything here is testable headless (tools/playtest/tests/plan_test.c):
//   - the window layout: our app top-left, the emulator bottom-left, the launcher on the right;
//   - a session's command line (and a queue's: one fighter through several games, one session each);
//   - reading what the session prints (its folder, its end), the router's `status` reply and its log's markers.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// --- games ----------------------------------------------------------------------------------------------------------

enum { PT_SSB64, PT_MELEE, PT_BRAWL, PT_SM4SH, PT_ULTIMATE, PT_GAMES };
extern const char *const kPtGameKeys[PT_GAMES];    // smdev's names: "ssb64", "melee", "brawl", "sm4sh", "ultimate"
extern const char *const kPtGameNames[PT_GAMES];   // "Super Smash Bros. (N64)", ...
extern const char *const kPtEmulators[PT_GAMES];   // "mupen64plus", "Dolphin", "Dolphin", "Cemu", "Eden"
int pt_game_parse(const char *key);                // -1 if none

// --- layout ---------------------------------------------------------------------------------------------------------

// A window's frame (title bar included) in screen points, origin at the main display's top-left (SDL's and Qt's
// coordinates on macOS).
typedef struct PtRect {
    int x, y, w, h;
} PtRect;

typedef struct PtLayout {
    PtRect engine;     // our app: top-left
    PtRect emu;        // the emulator: bottom-left
    PtRect launcher;   // this launcher: the rest, on the right
} PtLayout;

#define PT_TITLEBAR 28   // a macOS window's title bar, points (the frame minus the content)

// The usable area of the main display (SDL_GetDisplayUsableBounds: the menu bar and the Dock left out) split as the
// launcher arranges a session: two frames stacked on the left, each half the height, as wide as their content at
// 16:9 below a title bar of `titlebar` points (but never more than 2/3 of the width); the launcher takes the rest.
void pt_layout(PtRect usable, int titlebar, PtLayout *out);
// A frame's content area (what SDL positions and sizes): below the title bar.
PtRect pt_content(PtRect frame, int titlebar);

// --- a session's command --------------------------------------------------------------------------------------------

typedef struct PtSession {
    int game;                 // PT_*
    char fighter[48];         // data/fighters.toml id
    char opponent[48];        // the emulator side's opponent ("" = smdev's default, Fox)
    char opponents[160];      // our side's others, "G:F,G:F" ("" = drawn from the seed)
    char stage[48];           // both sides ("" = the game's default)
    bool solo, dummies;       // our side 1v1 / its others stand still with no bot (smdev --dummies)
    bool rotate;              // the opponents rotate (smdev --rotate: docs/PLAYTEST.md "Rotating the opponents"): P2-P4 the list's next three
    bool rotate_cpus;         // ... as CPUs, not dummies (smdev --rotate-cpus)
    char rotate_list[240];    // ... through this list "G:F,G:F" ("" = the game's roster), smdev --rotate-list
    bool bots_on;             // our side's CPUs fight from the start (smdev --bots-on; else they stand until toggled)
    bool human2;              // P2 is the router's pad 2 on both sides: our app's and the emulator's (no CPU there)
    int emu_cpu;              // SSB64/Melee/Brawl: the emulator opponent's CPU level (0 = a second player; -1 = default 3;
                              // not passed with human2: the emulator's P2 is then pad 2 too)
    int start;                // 0 emu (smdev's default), 1 engine, 2 mirror (the side the pads go to first)
    int dsu_port;             // the router's DSU port (+1 clients, +2 control); 0 = 26760
    bool arrange;             // pass `layout` to smdev (window positions)
    PtLayout layout;
    bool mute_emu;            // the emulator starts muted (smdev --mute emu); on by default, and the launcher keeps the last
                              // live Emulator sound toggle for the sessions after it
    bool record;              // record our side (smdev --record: SESSION/engine.smr, for --replay); off by default
    // tests and unattended runs (smdev verify's own flags)
    char fake[160];           // padrouter --fake
    bool headless;
    double seconds;           // 0 = until our app quits or End session
    bool no_emulator, no_engine, dry_run;
    bool warm;                // Ultimate's warm pool: smdev --warm (the emulator boots parked; SIGUSR1 starts the session)
} PtSession;

void pt_session_defaults(PtSession *s);

#define PT_ARGV_MAX 64
#define PT_ARG_LEN 256
typedef struct PtArgv {
    int n;
    char a[PT_ARGV_MAX][PT_ARG_LEN];
} PtArgv;

// `PYTHON SMDEV verify GAME FIGHTER ...`: the session's command. false if it would not fit (or no fighter).
bool pt_session_argv(const PtSession *s, const char *python, const char *smdev, PtArgv *out);
// The command as one shell-quoted line (for the UI and the logs).
void pt_argv_join(const PtArgv *v, char *out, size_t n);
int pt_control_port(const PtSession *s);   // the router's control port

// A queue: `base` once per game set in `games` (bit per PT_*) in game order, skipping the games whose bit is clear in
// `has_fighter` (the fighter isn't in that game). The opponents and the stage are per game, so a queue clears them
// (each session draws its own testbed and uses its game's default stage); returns the number written.
int pt_queue(const PtSession *base, unsigned games, unsigned has_fighter, PtSession *out, int max);

// The next fighters in the list (the launcher's fighter list order): `base` once for each of ids[start], ids[start + 1], ...
// up to the list's end or `max`, with the same settings and only the fighter changed (Ultimate's warm pool queues the
// fighters after the one chosen; docs/PLAYTEST.md "Warm pool"). Returns the number written.
int pt_fighter_queue(const PtSession *base, const char *const *ids, int nids, int start, PtSession *out, int max);

// --- the warm pool (Smash 4 and Ultimate: docs/PLAYTEST.md "Warm pool") -----------------------------------------------
//
// A queue item of a game with a pool (Smash 4, Ultimate) can be started ahead of time as `smdev verify ... --warm`: its
// emulator (Cemu, Eden) boots in a pool slot and waits at the match's start; the launcher starts the session with SIGUSR1 (instant) when the item's turn
// comes, or stops it (SIGINT) when the item leaves the window. The window is the `depth` items after the current one.

enum { PT_POOL_NONE, PT_POOL_STARTING, PT_POOL_BOOTING, PT_POOL_READY, PT_POOL_IN_USE, PT_POOL_STOPPING, PT_POOL_FAILED, PT_POOL_STATES };
extern const char *const kPtPoolNames[PT_POOL_STATES];   // "", "starting", "booting", "ready", "in use", "stopping", "failed"
#define PT_POOL_DEPTH 2   // Ultimate's warm items by default: with the session's own, the pool's three slots (tools/emu_bg.py eden_pool_slots)
#define PT_POOL_DEPTH_SM4SH 1   // Smash 4's: one parked Cemu (about 1.6 GB; tools/emu_bg.py cemu_pool_slots has three slots)

bool pt_pool_game(int game);   // a game with a warm pool (Smash 4, Ultimate)

typedef struct PtPoolItem {
    int game;        // PT_*
    bool waiting;    // not started yet (and not skipped)
    int pool;        // PT_POOL_*
} PtPoolItem;

// Which items should be warm: want[i] for the items cur+1 .. cur+depth that are waiting in a pool game (cur = -1: none
// started yet, so items 0 .. depth). Returns how many. (pt_pool_depth_for: the depth of the next item's game.) An item warm (starting, booting, ready) but not wanted is to be
// stopped; one wanted with pool NONE is to be started (a FAILED one is left alone).
int pt_pool_want(const PtPoolItem *items, int n, int cur, int depth, bool *want);
// The depth that applies now: the game of the first waiting item after `cur` picks depth[game] (0 when none waits).
int pt_pool_depth_for(const PtPoolItem *items, int n, int cur, const int depth[PT_GAMES]);

// A line of `smdev verify --warm`'s output: "warm GAME FIGHTER: booting ..." (its SIGUSR1 handler is in: BOOTING),
// "warm: slot N ..." (BOOTING, *slot = N), "warm: ready ..." (READY), "warm: stopped ..." (NONE), "warm: the emulator
// side ended ..." (FAILED). Returns the new PT_POOL_* or -1 for any other line.
int pt_parse_warm_line(const char *line, int *slot);

// Boots one at a time: a new warm item is started only while no other pooled emulator boots (an item STARTING or BOOTING, the
// current session's emulator still booting: `cur_booting`) and none is being stopped (`stopping`: their slots not yet
// free), so the session being waited for boots alone and the machine stays smooth for the one being played.
bool pt_pool_may_start(const PtPoolItem *items, int n, bool cur_booting, int stopping);

// What `emu_match.py --park` says of its boot (its output: emu_match.out in the warm smdev's folder
// /tmp/smashengine/edenpool/<smdev pid>/): "park: Eden|Cemu N booting in slot S" [" (its first boot: ...)"], "park: step NAME T s",
// "park: retry: ...", "park: ready: ...", "park: go (...)", "park: the match started ...", "... the boot failed twice ...".
typedef struct PtParkProgress {
    bool launched;     // an Eden or a Cemu was launched
    bool cold;         // its boot builds the slot's Metal compiler cache (about a minute more)
    int retries;       // boots killed and launched again (a stall or a crash; at most one)
    char step[24];     // the last boot step seen ("plugin", "title", ...; "" before the first)
    double step_t;     // seconds after the launch it showed
    bool ready;        // waiting at the match's start
    bool gone;         // the go was given
    bool started;      // the match runs (ready and gone, or reached after a go given while it booted)
    bool failed;       // the boot failed twice (emu_match ends; the launcher starts the fighter cold)
} PtParkProgress;
void pt_parse_park_out(const char *text, PtParkProgress *p);
bool pt_park_booting(const PtParkProgress *p);   // launched, not yet at the match start, not failed
// "booting 12 s: title screen" / "booting 70 s: building pipelines (the slot's first boot ...)" / "ready" / "match running";
// `for_s` is how long it has been booting (the launcher's clock).
void pt_park_describe(const PtParkProgress *p, double for_s, char *out, size_t n);

// --- reading the session --------------------------------------------------------------------------------------------

// One line of `smdev verify`'s output: "verify GAME FIGHTER: session PATH" and "session over: N markers; session
// folder PATH". Copies the path and returns 1 (the session started) or 2 (it ended), 0 for any other line.
int pt_parse_output_line(const char *line, char *path, size_t n);

typedef struct PtRouterStatus {
    bool ok;
    char mode[8];          // engine | emu | mirror
    unsigned markers;
    char source[8];        // adapter | fake
    char adapter[8];       // open | closed
    char why[12];          // (closed) missing | busy | refused | "" (an older router)
    bool ports[4];         // which of the adapter's ports have a pad
    unsigned long long reports;
    int engine_clients, n64_clients, probe_clients, dsu_clients;
    char cpus[32];         // our app's CPUs: "2:on,3:off,4:off", "none", "unknown" ("" from an older router)
    char emu_cpus[32];     // the emulator's, as its probe says ("unknown": no probe with CPU commands)
    char speed[8];         // the speed step ("1x", "0.5x"...; "" from an older router)
    bool paused;
    char sound_engine[4], sound_emu[4];   // each side's sound: "on" | "off" ("" from an older router; docs/PLAYTEST.md §2.3)
    bool has_rotate;       // the reply carried rotate= (a router new enough for the opponents' rotation)
    int rotate;            // the rotation's batch position, next minus previous (docs/PLAYTEST.md "Rotating the opponents")
} PtRouterStatus;
// The router's `status` reply ("ok mode=engine markers=0 source=fake adapter=closed ports=1000 ...").
bool pt_parse_status(const char *reply, PtRouterStatus *st);

typedef struct PtMarker {
    unsigned n;
    double t;              // seconds since the router started
    char mode[8], by[8];   // the live side; who dropped it (pad, cli, engine, emu)
    char note[96];
} PtMarker;
// A marker line of the router's log (router.jsonl), else false.
bool pt_parse_marker(const char *line, PtMarker *m);

#ifdef __cplusplus
}
#endif
