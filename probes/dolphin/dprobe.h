// dprobe.h — the C ABI between Dolphin's ProbeHost (Source/Core/Core/ProbeHost.{h,cpp} on the
// `probes` branch of ~/emulator_codebases/dolphin) and a probe module (a shared library).
//
// Dolphin loads the library named by $DOLPHIN_PROBE when a title boots, calls dprobe_open()
// with $DOLPHIN_PROBE_ARGS, and installs an HLE "start" hook at every address the module lists.
// on_hook(pc) then runs synchronously on the CPU thread right before the instruction at pc
// executes, with full access to guest memory and registers. on_field(), if set, runs at every
// video field whatever the game is doing (watchdogs, diagnostics). on_present(), if set, runs
// when the video interface presents a new XFB; inside it, save_frame() writes that XFB as a PNG
// (frame capture; needs a real video backend). set_unthrottled() (ABI 4) runs the emulator at unlimited speed with
// its audio muted until called again with 0 (--fast-boot: boot to the match quickly). set_speed() (ABI 5) runs it at a
// fraction of the normal speed, muted, for the playtest's slow motion (probe_play_tick's speed gate); stopping() (ABI 5)
// is true once the emulator is being stopped, for a probe that waits on the CPU thread.
//
// The struct layouts below must match ProbeHost.h (checked via abi_version/struct_size).
#pragma once
#include <stdint.h>
#include <stdio.h>

#define DPROBE_ABI_VERSION 5

typedef struct dprobe_host {
    uint32_t abi_version;
    uint32_t struct_size;
    const char *game_id;   // e.g. "GALE01"
    int revision;          // disc revision byte
    uint32_t (*r32)(uint32_t addr);
    uint16_t (*r16)(uint32_t addr);
    uint8_t (*r8)(uint32_t addr);
    void (*w32)(uint32_t addr, uint32_t v);
    void (*w16)(uint32_t addr, uint16_t v);
    void (*w8)(uint32_t addr, uint8_t v);
    uint32_t (*get_gpr)(int i);
    void (*set_gpr)(int i, uint32_t v);
    double (*get_fpr)(int i);
    uint32_t (*get_lr)(void);
    uint32_t (*get_pc)(void);
    uint32_t (*get_spr)(int spr);
    void (*invalidate_code)(uint32_t addr, uint32_t len);
    void (*request_stop)(void);
    int (*save_frame)(const char *path);  // only inside on_present; 0 = written
    // ABI 4: 1 = unlimited speed and the audio muted (and volume 0, VSync off), this run only (Dolphin's CurrentRun
    // config layer), presenting at most 10 frames/s (a window's presenter waits for the display); 0 = the configured
    // settings and every frame presented again. At once, from on_hook/on_field (the CPU thread).
    void (*set_unthrottled)(int on);
    // ABI 5: emulation at `factor` times the normal speed (0.25: a quarter), muted and VSync off while it is not 1, this run only
    // (the CurrentRun layer); 1 gives the session's own speed, mute, volume and VSync back. Ignored while unthrottled.
    void (*set_speed)(float factor);
    // ABI 5: 1 once the emulator is stopping; a wait on the CPU thread (the speed gate's pause) must end then.
    int (*stopping)(void);
} dprobe_host;

typedef struct dprobe_module {
    uint32_t abi_version;
    const char *name;
    const uint32_t *hooks;  // 0-terminated
    void (*on_hook)(uint32_t pc);
    void (*on_field)(void);  // optional: every video field, for watchdogs/diagnostics
    void (*shutdown)(void);
    void (*on_present)(uint32_t xfb_addr);  // optional: a new XFB is presented (physical address)
} dprobe_module;

// --- helpers shared by the game modules (dprobe.c) ---

extern const dprobe_host *g_host;

static inline uint32_t mem_r32(uint32_t a) { return g_host->r32(a); }
static inline uint16_t mem_r16(uint32_t a) { return g_host->r16(a); }
static inline uint8_t mem_r8(uint32_t a) { return g_host->r8(a); }
static inline float mem_rf32(uint32_t a) { union { uint32_t u; float f; } v = { g_host->r32(a) }; return v.f; }
static inline void mem_w32(uint32_t a, uint32_t v) { g_host->w32(a, v); }
static inline void mem_w16(uint32_t a, uint16_t v) { g_host->w16(a, v); }
static inline void mem_w8(uint32_t a, uint8_t v) { g_host->w8(a, v); }
static inline void mem_set_bits8(uint32_t a, uint8_t mask, int on)
{
    uint8_t b = mem_r8(a);
    mem_w8(a, on ? (uint8_t)(b | mask) : (uint8_t)(b & ~mask));
}

// Parsed $DOLPHIN_PROBE_ARGS: --inputs FILE --out FILE [--ticks N] [--symbols FILE]
// [--frames SPEC --frames-out DIR] [-v], or --play --inputs FILE [--frames ...]
// Play mode (tools/emu_match.sh): the module sets the scripted match up and then leaves it to the
// controllers: no trace, no inputs written, no tick limit or watchdog stop, and only the hooks the
// setup (and frame capture) need. Ticks are still counted, so --frames saves the frames it names.
typedef struct probe_args {
    const char *inputs, *out, *symbols;
    const char *frames, *frames_out;  // frame capture: tick list ("200-235,250") and output dir
    long max_ticks;  // 0 = default (last scripted tick + 60)
    int verbose;
    int play;
    int padlog;      // --padlog (play mode): port 1's pad as the game read it, logged when it changes (padrouter tests)
    // The emulator's CPUs in a verify session (docs/PLAYTEST.md §2; Melee's probe): --cpu-idle starts them standing
    // still (the game's own "Stop" behaviour), --cpu-router PORT takes tools/padrouter's CPU commands from its client
    // port (tools/padrouter/prcpu.h) to switch each between standing and fighting at its scripted level, and
    // --cpulog logs the CPUs' state now and then (tests).
    int cpu_idle;
    int cpu_router;  // 0: none
    // The playtest's "place" (docs/PLAYTEST.md): --marks "x,y,facing;x,y,facing;..." (each port's mark in the game's own
    // units, from data/playtest/marks.toml: tools/emu_match.py resolves it) for when the router's place command arrives
    // through --cpu-router's subscription (prcpu_place_pending); --placelog logs the placed fighters' state (tests).
    const char *marks;
    int placelog;
    int cpulog;
    // --fast-boot (play mode): the emulator runs unthrottled and muted from the module's opening until the match's
    // first tick (probe_play_tick), then at the configured speed (tools/emu_match.py; docs/PLAYTEST.md).
    int fast_boot;
    // --no-music (play mode; tools/emu_match.py --music off): the game's own music (BGM) volume held at 0, sound effects and
    // voices untouched (Melee: lbAudioAx's music volume; Brawl: the sound manager's BGM volume). Presentation only.
    int no_music;
    // The tick lock (--play; Melee and Brawl; dlock.h, docs/PLAYTEST.md §10): --lock-router PORT asks tools/padrouter's
    // client port for each match tick's pads at the game's pad hook and writes them into the game; --locklog FILE logs
    // a line per tick (tests).
    int lock_router;   // 0: off
    const char *locklog;
    // The playtest's speed (--play, with --cpu-router: the router's subscription; docs/PLAYTEST.md "Speed, pause and step"):
    // probe_play_tick holds each tick back while the router has the emulator paused (a step lets one through) and sets the
    // emulator's speed to the router's; --speedlog logs every tick with the milliseconds it began (tests).
    int speedlog;
    // --menu (Melee; research): boot to the game's main menu instead of a match and count ticks from the menu's
    // backdrop on (melee_probe.c "Menu mode"), so --frames captures the menu. No fighters, no trace lines.
    // --menu-bare: the same with only the backdrop drawn (the menu's panels, cursor and text hidden): 2.
    int menu;

    // --css-hold N (Brawl, trace mode): stay on the character select for N scene frames instead of the usual 30, then stop the
    // run there (no match); --frames then names character-select frames, saved as css_<N>.png (the menu backdrop's capture).
    long css_hold;
    // --challenger K (Brawl, trace mode; research/brawl/challenger.md): boot the "challenger approaching" screen (sqChallenger in place of
    // sqTitle) with hidden fighter K (1..14, the Challenger<K>.pac order), press A at the scene's frame --challenger-press F (0: never), stop
    // 40 frames after the scene ends (or at 600). --frames names the scene's frames, saved as chal_<N>.png; each sound the game starts or
    // stops is logged with the scene frame.
    long challenger, challenger_press;
    // Brawl: --adventure N boots the Subspace Emissary (sqAdventure in place of sqTitle) and runs N fields, the probe pressing A
    // (and Start now and then) through its menus and movies; --frames-out DIR saves a frame every --adventure-every fields
    // (adv_<field>.png) (research/brawl/subspace.md section 18).
    // --adventure-level AABBCCDD: the level the adventure starts with (AA BB CC: /STAGE/ADVENTURE/AABBCC.PAC, DD a letter after it, 1 = 'a'):
    // the sequence's level index is moved to that level's at sqAdventure::setAdventureCondition, so the level is set up as its own
    // --adventure-stick X: the control stick's x held in the level (100 = right: a scrolling level's enemies come on screen).
    // In the level each game frame writes one line to --out: the fighters and the enemies (brawl_probe.c adv_enemies).
    long adventure, adventure_every, adventure_stick;
    unsigned long adventure_level;
} probe_args;

// Input script (probes/TRACE.md §1), shared by the GameCube/Wii games.
#define SCRIPT_MAX_PORTS 4
#define SCRIPT_MAX_EVENTS 8192
typedef struct script_event {
    long tick;
    int port;
    uint32_t buttons;  // SCRIPT_BTN_* bits
    int8_t sx, sy, cx, cy;
    uint8_t la, ra;
} script_event;

enum {
    SCRIPT_BTN_A = 1 << 0, SCRIPT_BTN_B = 1 << 1, SCRIPT_BTN_X = 1 << 2, SCRIPT_BTN_Y = 1 << 3,
    SCRIPT_BTN_Z = 1 << 4, SCRIPT_BTN_R = 1 << 5, SCRIPT_BTN_L = 1 << 6, SCRIPT_BTN_START = 1 << 7,
    SCRIPT_BTN_DDOWN = 1 << 8, SCRIPT_BTN_DUP = 1 << 9, SCRIPT_BTN_DLEFT = 1 << 10, SCRIPT_BTN_DRIGHT = 1 << 11,
};

#define SCRIPT_MAX_PERCENT 64
typedef struct script_percent {
    long tick;       // tick whose start it applies at (0 = match start)
    int port;
    float value;     // in the game's own percent units
} script_percent;

typedef struct script {
    char fighters[SCRIPT_MAX_PORTS][32];  // "" = empty port
    int dummy[SCRIPT_MAX_PORTS];          // "dummy <port>": neutral input, no script lines, no CPU
    script_percent percent[SCRIPT_MAX_PERCENT];  // "percent <port> <value> [<tick>]", in tick order
    int npercent;
    char stage[32];
    int skip_entry;
    int items_off;       // always forced off; kept for the record
    int item_switch;     // "itemswitch all": the rules' item switches all on (Brawl; the frequency stays none)
    int item_freq;       // "items freq N" (Melee): StartMeleeRules.item_freq 0 (very low) .. 4 (very high); -1 = the mode's own
    int item_mask_set;   // "items only K ..." (Melee): StartMeleeRules.x20, the item switch, only these ItemKinds (0 .. 0x22) on
    uint64_t item_mask;
    int has_seed;
    uint32_t seed;       // "seed N": optional extension (Melee: HSD RNG seed at match setup)
    // Match options (TRACE.md §1; tools/emu_match.sh): "stocks N", "time M" (minutes, 0 = none),
    // "cpu <port> [<level>]", "costume <port> <n>", "items on". 0 / -1 = the probe's default.
    int stocks;
    int time_min;                        // -1 = not given
    int cpu_level[SCRIPT_MAX_PORTS];     // 0 = human
    int costume[SCRIPT_MAX_PORTS];
    script_event events[SCRIPT_MAX_EVENTS];
    int nevents;
} script;

typedef struct script_held {
    uint32_t buttons;
    int8_t sx, sy, cx, cy;
    uint8_t la, ra;
} script_held;

int parse_args(const char *s, probe_args *out);
int parse_script(const char *path, script *sc);
// Advance to `tick`, updating the held inputs of every port.
void script_advance(const script *sc, int *next_event, long tick, script_held held[SCRIPT_MAX_PORTS]);
// The next "percent" directive due at `tick` (advancing *next), or NULL when none is left for it.
const script_percent *script_percent_due(const script *sc, int *next, long tick);

// Tick sets for frame capture: SPEC is a comma list of ticks and inclusive ranges ("200-235,250").
#define TICKSET_MAX 65536
typedef struct tickset {
    uint8_t bits[TICKSET_MAX / 8];
    long lo, hi;  // smallest and largest member (hi < lo when empty)
} tickset;
int tickset_parse(const char *spec, tickset *ts);  // 0 = ok
static inline int tickset_has(const tickset *ts, long t)
{
    return t >= 0 && t < TICKSET_MAX && (ts->bits[t >> 3] >> (t & 7) & 1);
}

// Optional function-name lookup for RNG call sites (decomp symbol maps).
int symbols_load(const char *path);
const char *symbols_lookup(uint32_t addr, uint32_t *offset);

// Log to stderr with the module prefix.
void probe_log(const char *fmt, ...);
// Play mode, at each match tick's start (tick 0: the first, when the fighters exist; Ready/GO is still to come, so no
// pad can matter yet). At tick 0 it ends --fast-boot (the configured speed and mute again) and logs "match started"
// with the wall-clock time since the module was opened, then "boot: N fields in S s (F fields/s)", the video fields
// since then (dprobe_open counts them ahead of the game module's on_field; ~60/s = a boot at speed 1); at tick 180 it logs the seconds those 180 ticks took (3.0 at
// speed 1.0). tools/test_emu_fast_boot.py checks both.
void probe_play_tick(long tick);
// The speed gate of probe_play_tick (the playtest's slow motion, pause and step): `c` is the probe's router subscription (prcpu.h,
// opened in play mode only), 0 to detach. At each tick's start the router's speed state is applied (g_host->set_speed), and while
// the router has the emulator paused the tick waits (polling the router, the CPU thread idle between two ticks, the video as
// last presented) until a step is asked for: exactly one tick runs per step. Never in a trace.
struct PrCpu;
void probe_speed_attach(struct PrCpu *c, int speedlog);
