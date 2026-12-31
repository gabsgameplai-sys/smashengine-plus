// sm4sh_probe.c: Super Smash Bros. for Wii U probe, loaded into Cemu (branch `probes`) through
// CEMU_PROBE. It plays an input script (probes/TRACE.md) in a VS match and logs per-tick fighter
// state as JSONL. Addresses are in sm4sh_layout.h and documented in ADDRESSES.md.
//
// CEMU_PROBE_ARGS (space separated key=value):
//   script=<path>   input script (TRACE.md format, see below)          [required]
//   out=<path>      JSONL trace                                        [required]
//   ticks=<n>       stop after n traced ticks and quit Cemu
//   seed=<u32>      seed for all three game RNGs (default 0x5EED5EED); "keep" leaves the game's
//   raw=<path>      also dump each fighter object and its modules every tick (research aid)
//   dev=<port>      start the research server (devserver.c)
//   systrace=<path> log every MSC native call (sys id, arguments, result) during traced ticks, plus one
//                   "@ tick port status anim_frame fighter" line per fighter per tick; "auto" with batch=
//                   writes <trace>.sys for each test
//                   (research; v304: the interpreter's sys handler, ADDRESSES.md "MSC")
//   fxlog=<path>    log every effect request, kill and effect-manager slot start / end during traced ticks (JSONL, v304;
//                   on_fx_hook / fx_scan) and the ACMD sound commands run ("snd" rows: on_snd_hook); "auto" with batch=
//                   writes <trace>.fx for each test (the FX sweep)
//   sndlog=<path>   the sound rows alone (JSONL, v304): the ACMD sound commands run ("snd", as fxlog= writes them) and the
//                   sound module's own play / stop calls ("sndmod": on_sndmod_hook), whoever makes them (scripts, MSC, game
//                   code); without it the fxlog= file gets both
//   wavticks=<path> with Cemu's CEMU_AUDIO_WAV capture (run_probe.py --wav): one "tick frame" line per traced tick, the
//                   sample frames (48 kHz, per channel) the WAV holds when the tick's update starts (cemu_probe_audio)
//   marks=x,y,f;... play mode: the playtest's place marks per port (data/playtest/marks.toml, tools/emu_match.py resolve_marks)
//   placeseq=<path> play mode: the router's place count, written by emu_match's PlaceBridge; the probe places every fighter when it
//                   grows (place_frame, docs/PLAYTEST.md §15); placelog=1 logs the fighters for 40 frames after each place
//   padlive=1       (research) human ports 1-3 read their controller, not the script; recdump=1 logs the player
//                   records at the setup (recdump=2 the whole 0x3A0 bytes); p2pad=N sets a human port's controller byte (record +9)
//   gamepadlog=1    (research) log the tick of every GamePad (VPAD channel 0) read in a match
//   menu=1          drive the menus from boot into the match (sm4sh_menu.c); otherwise start
//                   the match by hand or through the research server
//   batch=<path>    run several scripts in one boot (with menu=1, or direct=1: the next match is started
//                   by the title demo start again, no menus): each line of the file is
//                   "<script> <out> <ticks>"; after each test the match is quit and the menus
//                   are driven into the next one (sm4sh_menu.c). Replaces script/out/ticks.
//
// Hooks (all run on the game's main thread, inside the game tick):
//   SM4SH_SCENE_UPDATE          every scene's per-frame update; for the battle scene it is the
//                               start of a game tick: log the previous tick, advance the script,
//                               then this tick's inputs are pending.
//   SM4SH_SCENE_FACTORY         a scene is created: seed the RNGs (with seed=...)
//   SM4SH_PADCOPY_AFTER_REFRESH each fighter's control module copies its input source once per
//                               tick; right after the source refreshed itself from the controller
//                               (or the CPU) we overwrite it with the script's values, so the
//                               fighter reads exactly them on this tick.
//
// Script sticks are the game's own floats (-1..1); buttons are letters mapped to the game's
// button bits: A attack, B special, X/Y jump, L/R guard, Z grab (guard|catch, as the GamePad's
// ZL/ZR), d/u taunt down/up. Ports are fighter slots (0 = P1). Every port with a fighter is
// driven by the script, neutral until its first line. "dummy <port>" forbids input lines for
// the port (it's neutral anyway, CPU included: its AI's input is overwritten). "human <port>" (1-3,
// direct=1) makes the port a human player on Cemu's Pro Controller instead of the demo's CPU (ADDRESSES.md,
// "A second human"): in a trace its input lines drive it as port 0's do, with no AI behind them. "percent <port>
// <value> [<tick>]" writes the fighter's damage at the start of <tick>; without a tick, once
// the fighter has left its entrance (the game zeroes damage before then). "meter <port> <value> [<tick>]" does the same
// for the fighter's meter, instance float 0x2F (Little Mac's power meter, Cloud's Limit gauge; v304 only): a write, not a
// fill, so the game's own side effects of a fill (Cloud's Limit flags) are not made by it.
//
// "place <tick> <port> <x> <y> <facing>": the playtest's place of that fighter before tick <tick>'s update (place_frame; tests).
//
// "gamepad" (no arguments): port 0's input lines are the GamePad's raw sample instead (VPAD channel 0, through
// cemu_probe_vpad), so the game's own controls mapping turns them into the input source (the C-stick's action, A + B,
// tap jump); the source is not overwritten. Letters are GamePad buttons (Z and l are ZL, r is ZR, S is +), the sticks
// raw -1..1 (the game processes them: 0.61 -> 0.737). The game reads the GamePad on its own cadence, not once per tick
// (ADDRESSES.md "GamePad route"): an input lands 1 or 2 ticks after its line, and one held a single tick can be missed.
// "tapjump off <port>": the probe clears the port's tap-jump bit (0x8000) in its source every tick after the refresh.
//
// Ticks are numbered by the battle scene's frame counter (tick = frame + 3); the trace starts at
// tick 4, the first counted frame (see on_tick). Hit data (TRACE.md §2.1) is read from the
// fighter and its attack/damage/hit/shield modules; events are derived by comparing ticks.
//
// The trace's "rng" is recovered, not hooked: the game inlines its xorshift everywhere, so each
// tick the probe steps every state forward from last tick's value to this tick's and logs the
// values drawn in between, in order, with the generator as the site (ADDRESSES.md, RNG).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cemu_probe.h"
#include "devserver.h"
#include "sm4sh_layout.h"
#include "sm4sh_menu.h"

#define MAX_PORTS 4
#define MAX_EVENTS 8192

static const cemu_probe_host *H;
static FILE *s_out, *s_raw, *s_rawx, *s_systrace;
static long s_max_ticks;
static long s_tick = -1;
static char s_shot_trigger[512];   // research (probe arg shottrigger=PATH@TICK): create PATH once the match reaches that tick (Cemu's CEMU_DRAWLOG_TRIGGER)
static long s_shot_tick = -1;
static int s_shot_made;
static FILE *s_shot_times;   // PATH.ticks: "tick wall-clock seconds" of every tick from the trigger on (tools/sidebyside.py pairs the draw log's frames,
                             // by their files' times, with the ticks: a still scene has no traced position to place its frames by)
static int s_seed_mode = 1;           // 1 = force s_seed, 0 = keep the game's
static uint32_t s_seed = 0x5EED5EEDu;
static int s_hooks_installed;
// play=1 (tools/emu_match.sh; with direct=1): set the script's match up through the demo route, then
// leave it to the controllers: no trace, no input override, no seed, no quit. Script match options
// read here: "time <minutes>" (the rules' time limit, default 2) and "items on|off". The input watch (play_watch_*) logs
// whether player 1 takes the GamePad's input ("sm4sh probe: play: ..." lines; docs/PLAYTEST.md §15).
static int s_play, s_log_scenes;
static int s_padlog;   // padlog=1 (play): the GamePad as the game read it, logged when it changes (tools/padrouter tests)
static int s_time_min = -1;
// park=<dir> (play; the playtest's warm pool, docs/PLAYTEST.md "Warm pool"): at the match's first fighter frame (the battle scene's
// first update with port 0's fighter made and the battle frame counter still 0) the emulation thread writes <dir>/parked ("1")
// and sleeps in 20 ms steps until <dir>/park.go exists, then runs the frame on. parksecs=S (traces): the same hold for S seconds
// at the first traced update of the battle scene, so a held match can be compared with a cold one.
static char s_park_dir[512];
static double s_park_secs;
static int s_parked;
// "stocks N" (direct route): a stock match with N stocks; the time limit is the script's "time M" or none
static int s_stocks;
// ui_ids=a,b,c,d (research): the character-select ids to give the demo setup, logged with the kinds
// the game makes of them, then quit (how the table in ui_id_of_kind was read)
static int s_ui_ids[4];
static uint32_t s_rng_prev[SM4SH_RNG_COUNT][4];
static int s_rng_valid;

// ---------------------------------------------------------------- guest memory

static uint8_t *G(uint32_t a) { return H->membase + a; }
// Guest reads outside code/MEM2 return 0: a pointer followed through a wrong layout offset (new
// builds) must not crash the host (Cemu leaves most of the 4 GB guest space unmapped).
static int readable(uint32_t a) { return a >= 0x01000000u && a < 0x50000000u - 4; }
static uint32_t r32(uint32_t a)
{
    if (!readable(a)) return 0;
    const uint8_t *p = G(a);
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
static float rf(uint32_t a) { uint32_t u = r32(a); float f; memcpy(&f, &u, 4); return f; }
static void w32(uint32_t a, uint32_t v) { uint8_t *p = G(a); p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void wf(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); w32(a, u); }
static int is_mem2(uint32_t a) { return a >= 0x10000000u && a < 0x50000000u; }

uint32_t sm4sh_r32(uint32_t a) { return r32(a); }
void sm4sh_w32(uint32_t a, uint32_t v) { w32(a, v); }
uint8_t *sm4sh_ptr(uint32_t a) { return G(a); }

// research (memdump=ADDR:LEN:PATH[@TICK][;...]): guest ranges to files (inside or outside the repo), at the rules apply (no tick) or each
// time the trace reaches that tick (a later match in the same boot, e.g. sudden death, writes the file again)
static char s_memdump[1024];
static void memdump(long tick)
{
    for (const char *q = s_memdump; q && *q; q = strchr(q, ';') ? strchr(q, ';') + 1 : NULL) {
        unsigned a, len;
        char path[400];
        const char *at = strchr(q, '@'), *end = strchr(q, ';');
        if (at && end && at > end) at = NULL;
        if ((tick < 0) != !at || (at && atol(at + 1) != tick)) continue;
        if (sscanf(q, "%x:%x:%399[^@;]", &a, &len, path) == 3 && readable(a) && readable(a + len)) {
            FILE *f = fopen(path, "wb");
            if (f) fwrite(G(a), 1, len, f), fclose(f);
            fprintf(stderr, "[probe] memdump %08x+%x -> %s (tick %ld)\n", a, len, path, tick);
        }
    }
}

// research (mempoke=ADDR:BYTE@TICK[;...]): a guest byte written when the trace reaches that tick
static char s_mempoke[512];
static void mempoke(long tick)
{
    for (const char *q = s_mempoke; q && *q; q = strchr(q, ';') ? strchr(q, ';') + 1 : NULL) {
        unsigned a, v;
        long t;
        if (sscanf(q, "%x:%x@%ld", &a, &v, &t) == 3 && t == tick && readable(a)) {
            fprintf(stderr, "[probe] mempoke %08x: %02x -> %02x (tick %ld)\n", a, *G(a), v & 0xFF, tick);
            *G(a) = (uint8_t)v;
        }
    }
}

// ---------------------------------------------------------------- script

typedef struct { long tick; int port; uint32_t buttons, pad; float sx, sy, cx, cy, l, r; } input_event;
typedef struct { uint32_t buttons, pad; float sx, sy, cx, cy, l, r; int scripted; } held_input;

static input_event s_events[MAX_EVENTS];
static int s_nevents, s_next_event;
static held_input s_held[MAX_PORTS];
static int s_dummy[MAX_PORTS];                 // "dummy <port>"
static int s_human[MAX_PORTS];                 // "human <port>": ports 1-3 a human player instead of the demo's CPU
static int s_padlive;                          // padlive=1 (research): human ports 1-3 read their controller, no script
// "gamepad": port 0's input lines drive the GamePad (VPAD channel 0) before the game reads it, so the game's own
// controls mapping (C-stick action, tap jump, ...) applies; its input source is not overwritten. See cemu_probe_vpad.
static int s_gamepad;
// "tapjump off <port>": the port's input source loses its tap-jump bit (0x8000) every tick, right after its refresh: the bit
// is how the game's Tap Jump setting reaches the fighter (ADDRESSES.md "Input source"); the setting itself is not changed
static int s_notapjump[MAX_PORTS];
static uint32_t s_gamepad_prev;               // last written VPAD hold (trig / release, stick emulation hysteresis)
static int s_gamepad_log;                      // gamepadlog=1 (research): the tick of every GamePad read in a match
static int s_recdump;                          // recdump=1 (research): the player records at the setup, before and after
static int s_p2pad = -1;                       // p2pad=N (research): record +9 for a human port 1-3
static int s_rulesdump;                        // rulesdump=1 (research): the rules block at the apply and GameInfo at the first frame
static char s_rulepoke[256];                   // rulepoke=OFF:VAL,... (research): bytes of the rules block written at the apply
// "loadout PORT DIGITS" (the sim's syntax, "loadout 0 1211"): a fighter's custom specials (a Mii's special variants). When the fighter is
// made, the game's code (0x02E14E60, v304) reads the four slots' variants from its custom set (0x02E11B08(fighter) + 0xCC, u32 each, 0..2)
// and gives them to the MSC's variant callback (claims sm4sh.mii.custom-set, sm4sh.mii.variant-tables). The demo route's sets are all 0;
// at SM4SH_CUSTOM_SET_LOAD the probe writes the script's there (ADDRESSES.md "Custom specials").
static int s_loadout[MAX_PORTS][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 }, { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };
// "items only S ..." (PB-W-S4-ITEMS): items on with only these item switches (the rules menu's, param/ui/ui_item_switch_db.bin's
// switch number): both GameInfo masks get bit S of big-endian u32 word S / 32 (ADDRESSES.md "GameInfo"); "items freq N" writes
// GameInfo +0x48, the rules' item frequency (0 none .. 5 very high; the demo's 2)
static int s_item_only, s_item_freq = -1;
static uint32_t s_item_bits[6];
#define MAX_PERCENT 64
static struct { long tick; int port; float value; int meter; } s_percent[MAX_PERCENT]; // "percent|meter <port> <value> [<tick>]"
static int s_npercent, s_next_percent;
static int s_seen_entry[MAX_PORTS], s_in_play[MAX_PORTS];
static long s_in_play_tick[MAX_PORTS];
// last tick's hit-related state per fighter slot (dump_events)
typedef struct { int valid; float percent; uint8_t dmg[DM_RECORD_SIZE]; uint32_t lag; float hit_pos[2]; int32_t status; } ft_prev;
static ft_prev s_prev[SM4SH_FIGHTER_SLOTS];
static void jf(FILE *o, const char *key, float v);
static void write_vec(FILE *o, const char *key, uint32_t a, int n);
// weapons seen (the items list; see scan_weapons)
#define MAX_WEAPONS 0x400
typedef struct {
    uint8_t live;          // live on the last scan
    uint8_t seen;          // live on the scan before (to find removals)
    uint32_t id, kind;
    int owner;             // owner port as of the last scan
} wp_track;
static wp_track s_wp[MAX_WEAPONS];
static uint32_t s_wp_serial;
#define IT_MAX 0x40
static struct { int live; uint32_t kind; uint32_t id; } s_it[IT_MAX];
static uint32_t s_it_serial, s_it_stride;
static int s_wp_order[MAX_WEAPONS], s_nwp_order;   // tracked slots in spawn order (live or just removed)
#define BOX_SETTLE 90   // v304: leg bones still drift ~1e-5 between runs 64 ticks after the entrance
sm4sh_setup g_setup = { .kind = { -1, -1, -1, -1 }, .stage = -1, .items_off = 1 };

static int kind_by_name(const char *name)
{
    for (int k = 0; k < g_layout->nkinds; k++) {
        uint32_t p = r32(SM4SH_FIGHTER_NAMES + 4 * k);
        if (is_mem2(p) && !strcmp((const char *)G(p), name)) return k;
    }
    return -1;
}

static const char *kind_name(int kind)
{
    if (kind < 0 || kind >= g_layout->nkinds) return NULL;
    uint32_t p = r32(SM4SH_FIGHTER_NAMES + 4 * kind);
    return is_mem2(p) ? (const char *)G(p) : NULL;
}

static int parse_buttons(const char *s, uint32_t *out)
{
    uint32_t b = 0;
    if (strcmp(s, "-"))
        for (; *s; s++) {
            switch (*s) {
            case 'A': b |= GB_ATTACK; break;
            case 'B': b |= GB_SPECIAL; break;
            case 'X': case 'Y': b |= GB_JUMP; break;
            case 'L': case 'R': b |= GB_GUARD; break;
            case 'Z': b |= GB_GUARD | GB_CATCH; break;
            case 'd': b |= GB_APPEAL_LW; break;
            case 'u': b |= GB_APPEAL_HI; break;
            case 'l': b |= GB_APPEAL_S | GB_APPEAL_SL; break;   // the side taunt, D-pad left / right (the game's own word: 0x2800 / 0x4800)
            case 'r': b |= GB_APPEAL_S | GB_APPEAL_SR; break;
            case 'S': case 'U': case 'D': break; // no such input in a battle
            default: return -1;
            }
        }
    *out = b;
    return 0;
}

// VPAD button bits (Cemu src/input/emulated/VPADController.cpp) for "gamepad" scripts
#define VPAD_A 0x8000u
#define VPAD_B 0x4000u
#define VPAD_X 0x2000u
#define VPAD_Y 0x1000u
#define VPAD_L 0x0020u
#define VPAD_R 0x0010u
#define VPAD_ZL 0x0080u
#define VPAD_ZR 0x0040u
#define VPAD_PLUS 0x0008u
#define VPAD_UP 0x0200u
#define VPAD_DOWN 0x0100u
#define VPAD_STICK_L_UP 0x10000000u
#define VPAD_STICK_L_DOWN 0x08000000u
#define VPAD_STICK_L_LEFT 0x40000000u
#define VPAD_STICK_L_RIGHT 0x20000000u
#define VPAD_STICK_R_UP 0x01000000u
#define VPAD_STICK_R_DOWN 0x00800000u
#define VPAD_STICK_R_LEFT 0x04000000u
#define VPAD_STICK_R_RIGHT 0x02000000u

// The same letters as GamePad buttons: Z is ZL, l / r are ZL / ZR, S is +.
static uint32_t pad_buttons(const char *s)
{
    uint32_t b = 0;
    if (strcmp(s, "-"))
        for (; *s; s++) {
            switch (*s) {
            case 'A': b |= VPAD_A; break;
            case 'B': b |= VPAD_B; break;
            case 'X': b |= VPAD_X; break;
            case 'Y': b |= VPAD_Y; break;
            case 'L': b |= VPAD_L; break;
            case 'R': b |= VPAD_R; break;
            case 'Z': case 'l': b |= VPAD_ZL; break;
            case 'r': b |= VPAD_ZR; break;
            case 'S': b |= VPAD_PLUS; break;
            case 'd': b |= VPAD_DOWN; break;
            case 'u': b |= VPAD_UP; break;
            }
        }
    return b;
}

// Cemu's stick emulation bits (VPADController::VPADRead: 0.5 to set, held down to 0.1)
static uint32_t stick_bits(float x, float y, uint32_t prev, uint32_t left, uint32_t right, uint32_t down, uint32_t up)
{
    uint32_t b = 0;
    if (x <= -0.5f || ((prev & left) && x <= -0.1f)) b |= left;
    else if (x >= 0.5f || ((prev & right) && x >= 0.1f)) b |= right;
    if (y <= -0.5f || ((prev & down) && y <= -0.1f)) b |= down;
    else if (y >= 0.5f || ((prev & up) && y >= 0.1f)) b |= up;
    return b;
}

// Fighter names must wait for the game's data (the name table lives in cross_f's data section,
// which is only there once the module is loaded), so the script is parsed in two passes.
static char *s_script_text;

// direct=1 (v304): start the match without the menus, through the title's demo battle. At the
// title sequence's first update the probe runs its "start the demo battle" member instead; in the
// demo's setup it replaces the random fighters, player count and stage with the script's, asks
// for entrances, builds the VS rules instead of the demo's, then makes the player records and
// rules what the VS menus produce (ADDRESSES.md, "Direct match setup"). Boot to first tick: ~10 s.
static int s_direct, s_direct_triggered;
#define SM4SH_PLAYER_STRIDE 0x3A0u
// Character-select fighter ids (the setup's u8 ids; the game maps them to kinds), v304: id 0x01-0x3A
// for every playable kind (0x3B-0x48 give none). Read with the ui_ids= calibration below (each id given
// to the demo setup, the kind its player record got logged; ADDRESSES.md "Direct match setup"):
// kind + 1 but for the Smash 4 base roster's late additions, which sit after Shulk: Jigglypuff 0x2E,
// Lucina 0x2F, Dark Pit 0x30, and Dr. Mario .. Shulk moved up to 0x24-0x2D. Mario 0x04, Fox 0x0A and
// Bayonetta 0x39 are the ids the menu-driven matches showed.
static int ui_id_of_kind(int kind)
{
    switch (kind) {
    case 35: return 0x2E;   // purin
    case 36: return 0x24;   // mariod
    case 37: return 0x2F;   // lucina
    case 38: return 0x30;   // pitb
    default:
        if (kind >= 39 && kind <= 47) return kind - 2;   // rosetta .. shulk: 0x25-0x2D
        if (kind >= 0 && kind <= 57) return kind + 1;
        return -1;
    }
}

// batch=: the tests, and which one is running
#define MAX_BATCH 64
static struct { char *script, *out; long ticks; } s_batch[MAX_BATCH];
static int s_nbatch, s_batch_i = -1;

// the playtest's place: its state (the code is place_frame's section, below)
#define PLACE_LOG_FRAMES 40
#define PLACE_HITLAG_WAIT 120
#define PLACE_AGAIN_FRAMES 60   // frames a place out of the air is watched for its landing
#define SM4SH_ST_WAIT 0x00
#define SM4SH_ST_DEAD 0xB1
#define SM4SH_ST_REBIRTH 0xB2
#define SM4SH_ST_STANDBY 0x14C
typedef struct { float x, y, f; int on; } place_mark;
static place_mark s_marks[MAX_PORTS];          // marks= (play mode)
static char s_place_seq[600];                  // placeseq=
static int s_placelog;
static unsigned s_place_seen;                  // play: the router's count taken so far
static long s_place_frame;                     // play: battle frames counted (the placelog's tick)
static place_mark s_place_want[MAX_PORTS];     // per port: the mark it waits to be placed at
// placed out of the air, a ledge hang or lifted off its floor: frames left to watch it for its landing (place_frame); its mark
static int s_place_again[MAX_PORTS];
static place_mark s_place_again_at[MAX_PORTS];
static long s_place_since, s_placelog_until = -1;
#define MAX_PLACE 64
static struct { long tick; int port; float x, y, f; } s_place_lines[MAX_PLACE];   // script `place` lines
static int s_nplace, s_next_place;

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = calloc(1, (size_t)n + 1);
    if (fread(t, 1, (size_t)n, f) != (size_t)n) { free(t); t = NULL; }
    fclose(f);
    return t;
}

static int parse_script(void)
{
    char *text = strdup(s_script_text), *save = NULL;
    int lineno = 0;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *tok[12];
        int n = 0;
        for (char *t = strtok(line, " \t\r"); t && n < 12; t = strtok(NULL, " \t\r")) tok[n++] = t;
        if (n == 0) continue;
        if (!strcmp(tok[0], "fighters")) {
            for (int i = 1; i < n && i <= MAX_PORTS; i++) {
                g_setup.kind[i - 1] = -1;
                if (!strcmp(tok[i], "-")) continue;
                g_setup.kind[i - 1] = kind_by_name(tok[i]);
                if (g_setup.kind[i - 1] < 0) { fprintf(stderr, "script:%d: unknown fighter %s\n", lineno, tok[i]); return 1; }
            }
        } else if (!strcmp(tok[0], "stage") && n == 2) {
            g_setup.stage = sm4sh_stage_by_name(tok[1]);
            if (g_setup.stage < 0) { fprintf(stderr, "script:%d: unknown stage %s\n", lineno, tok[1]); return 1; }
        } else if (!strcmp(tok[0], "skip_entry") && n == 1) {
            g_setup.skip_entry = 1;
            fprintf(stderr, "script:%d: skip_entry is not supported yet; entrances play\n", lineno);
        } else if (!strcmp(tok[0], "items") && n == 2) {
            g_setup.items_off = !strcmp(tok[1], "off");
        } else if (!strcmp(tok[0], "stocks") && n == 2) {
            s_stocks = atoi(tok[1]);
            if (s_stocks < 1 || s_stocks > 99) { fprintf(stderr, "script:%d: stocks 1-99\n", lineno); return 1; }
        } else if (!strcmp(tok[0], "items") && n >= 3 && !strcmp(tok[1], "only")) {
            g_setup.items_off = 0;
            s_item_only = 1;
            for (int i = 2; i < n; i++) {
                int b = atoi(tok[i]);
                if (b < 0 || b >= 192) { fprintf(stderr, "script:%d: item switch 0-191\n", lineno); return 1; }
                s_item_bits[b / 32] |= 1u << (b % 32);
            }
        } else if (!strcmp(tok[0], "items") && n == 3 && !strcmp(tok[1], "freq")) {
            s_item_freq = atoi(tok[2]);
        } else if ((!strcmp(tok[0], "cpu") && (n == 2 || n == 3)) || (!strcmp(tok[0], "costume") && n == 3)) {
            // match options this route doesn't set yet (ports 1-3 are always CPUs on the demo route)
        } else if (!strcmp(tok[0], "loadout") && n == 3) {
            int p = atoi(tok[1]);
            if (p < 0 || p >= MAX_PORTS || strlen(tok[2]) != 4) { fprintf(stderr, "script:%d: loadout PORT DIGITS (four of 1-3)\n", lineno); return 1; }
            for (int k = 0; k < 4; k++) {
                if (tok[2][k] < '1' || tok[2][k] > '3') { fprintf(stderr, "script:%d: loadout digits 1-3\n", lineno); return 1; }
                s_loadout[p][k] = tok[2][k] - '1';
            }
        } else if (!strcmp(tok[0], "time") && n == 2) {
            s_time_min = atoi(tok[1]);
            if (s_time_min < 1 || s_time_min > 99) { fprintf(stderr, "script:%d: time 1-99 minutes\n", lineno); return 1; }
        } else if (!strcmp(tok[0], "dummy") && n == 2) {
            int p = atoi(tok[1]);
            if (p < 0 || p >= MAX_PORTS) { fprintf(stderr, "script:%d: bad port\n", lineno); return 1; }
            s_dummy[p] = 1;
        } else if (!strcmp(tok[0], "tapjump") && n == 3 && !strcmp(tok[1], "off")) {
            int p = atoi(tok[2]);
            if (p < 0 || p >= MAX_PORTS) { fprintf(stderr, "script:%d: bad port\n", lineno); return 1; }
            s_notapjump[p] = 1;
        } else if (!strcmp(tok[0], "gamepad") && n == 1) {
            s_gamepad = 1;
        } else if (!strcmp(tok[0], "human") && n == 2) {
            int p = atoi(tok[1]);
            if (p < 1 || p >= MAX_PORTS) { fprintf(stderr, "script:%d: human takes port 1-3 (port 0 is always human)\n", lineno); return 1; }
            s_human[p] = 1;
        } else if ((!strcmp(tok[0], "percent") || !strcmp(tok[0], "meter")) && (n == 3 || n == 4)) {
            s_percent[s_npercent].meter = !strcmp(tok[0], "meter");
            if (s_npercent == MAX_PERCENT) { fprintf(stderr, "script:%d: too many percent lines\n", lineno); return 1; }
            s_percent[s_npercent].port = atoi(tok[1]);
            s_percent[s_npercent].value = strtof(tok[2], 0);
            s_percent[s_npercent].tick = n == 4 ? atol(tok[3]) : 0;
            if (s_percent[s_npercent].port < 0 || s_percent[s_npercent].port >= MAX_PORTS || s_percent[s_npercent].tick < 0 ||
                (s_npercent && s_percent[s_npercent].tick < s_percent[s_npercent - 1].tick)) {
                fprintf(stderr, "script:%d: bad port or ticks out of order\n", lineno);
                return 1;
            }
            s_npercent++;
        } else if (!strcmp(tok[0], "place") && n == 6) {
            // the playtest's place before tick <tick>'s update (place_frame): place <tick> <port> <x> <y> <facing>
            int p = atoi(tok[2]);
            long t = atol(tok[1]);
            if (s_nplace == MAX_PLACE || p < 0 || p >= MAX_PORTS || (s_nplace && t < s_place_lines[s_nplace - 1].tick)) {
                fprintf(stderr, "script:%d: place TICK PORT X Y FACING (ticks in order, at most %d lines)\n", lineno, MAX_PLACE);
                return 1;
            }
            s_place_lines[s_nplace].tick = t, s_place_lines[s_nplace].port = p;
            s_place_lines[s_nplace].x = strtof(tok[3], 0), s_place_lines[s_nplace].y = strtof(tok[4], 0);
            s_place_lines[s_nplace].f = strtof(tok[5], 0) < 0 ? -1.0f : 1.0f;
            s_nplace++;
        } else if (n == 5 || n == 7 || n == 9) {
            input_event *e = &s_events[s_nevents];
            if (s_nevents == MAX_EVENTS || parse_buttons(tok[2], &e->buttons)) {
                fprintf(stderr, "script:%d: bad input line\n", lineno);
                return 1;
            }
            e->pad = pad_buttons(tok[2]);
            e->tick = atol(tok[0]);
            e->port = atoi(tok[1]);
            e->sx = strtof(tok[3], 0); e->sy = strtof(tok[4], 0);
            e->cx = n >= 7 ? strtof(tok[5], 0) : 0; e->cy = n >= 7 ? strtof(tok[6], 0) : 0;
            e->l = n >= 9 ? strtof(tok[7], 0) : 0; e->r = n >= 9 ? strtof(tok[8], 0) : 0;
            if (e->port < 0 || e->port >= MAX_PORTS || (s_nevents && e->tick < s_events[s_nevents - 1].tick)) {
                fprintf(stderr, "script:%d: bad port or ticks out of order\n", lineno);
                return 1;
            }
            s_nevents++;
        } else {
            fprintf(stderr, "script:%d: unrecognized line\n", lineno);
            return 1;
        }
    }
    free(text);
    for (int i = 0; i < s_nevents; i++)
        if (s_dummy[s_events[i].port]) {
            fprintf(stderr, "script: port %d is a dummy but has input lines\n", s_events[i].port);
            return 1;
        }
    // Every port with a fighter is driven by the script (neutral until its first line). A CPU's
    // input source is overwritten after the AI refreshed it, so a "dummy" (or any unscripted
    // port) never acts: that is the no-input dummy.
    for (int p = 0; p < MAX_PORTS; p++) s_held[p].scripted = g_setup.kind[p] >= 0 && !(s_padlive && s_human[p]);
    if (s_gamepad) s_held[0].scripted = 0;   // the GamePad drives it (cemu_probe_vpad)
    return 0;
}

// Everything one test sets up or accumulates, back to the state before its script was read.
// systrace=auto (with batch=): one MSC call log per test, <trace>.sys
static int s_systrace_auto;
static void open_systrace(const char *out)
{
    char path[1024];
    snprintf(path, sizeof path, "%s.sys", out);
    if (s_systrace) fclose(s_systrace);
    s_systrace = fopen(path, "w");
    if (!s_systrace) fprintf(stderr, "sm4sh probe: cannot write %s\n", path);
}

// fxlog=PATH, or auto (with batch=): <trace>.fx per test (on_fx_hook, fx_scan)
static FILE *s_fxlog;
static int s_fxlog_auto;
static FILE *s_sndlog;       // sndlog=: the sound rows (else they go to s_fxlog)
static FILE *s_wavticks;     // wavticks=: tick -> WAV sample frame
static uint64_t s_audio_frames;
static uint32_t s_audio_channels;
static FILE *snd_out(void) { return s_sndlog ? s_sndlog : s_fxlog; }

// Cemu (probes branch, CEMU_AUDIO_WAV): after each 3 ms TV frame written to the WAV, the frames written so far.
void cemu_probe_audio(uint64_t frames, uint32_t channels)
{
    s_audio_frames = frames;
    s_audio_channels = channels;
}
static struct { uint32_t live, id, owner; } s_fxm[SM4SH_FX_SLOTS];
static void fx_scan(long tick);
static void sndmod_flush(void);
static void sndmod_install(void);
static void open_fxlog(const char *out)
{
    char path[1024];
    snprintf(path, sizeof path, "%s.fx", out);
    if (s_fxlog) fclose(s_fxlog);
    s_fxlog = fopen(path, "w");
    if (!s_fxlog) fprintf(stderr, "sm4sh probe: cannot write %s\n", path);
}

static void reset_test(void)
{
    memset(s_fxm, 0, sizeof s_fxm);
    s_nevents = s_next_event = 0;
    memset(s_held, 0, sizeof s_held);
    memset(s_dummy, 0, sizeof s_dummy);
    memset(s_human, 0, sizeof s_human);
    s_gamepad = 0, s_gamepad_prev = 0;
    memset(s_notapjump, 0, sizeof s_notapjump);
    s_npercent = s_next_percent = 0;
    memset(s_seen_entry, 0, sizeof s_seen_entry);
    memset(s_in_play, 0, sizeof s_in_play);
    memset(s_in_play_tick, 0, sizeof s_in_play_tick);
    memset(s_prev, 0, sizeof s_prev);
    memset(s_wp, 0, sizeof s_wp);
    s_wp_serial = 0;
    memset(s_it, 0, sizeof s_it);
    s_it_serial = 0;
    s_it_stride = 0;
    s_nwp_order = 0;
    s_rng_valid = 0;
    s_tick = -1;
    s_shot_made = 0;
    g_setup = (sm4sh_setup){ .kind = { -1, -1, -1, -1 }, .stage = -1, .items_off = 1 };
    s_item_only = 0, s_item_freq = -1;
    memset(s_item_bits, 0, sizeof s_item_bits);
    memset(s_loadout, 0xFF, sizeof s_loadout);
    s_nplace = s_next_place = 0;
    memset(s_place_again, 0, sizeof s_place_again);
    memset(s_place_want, 0, sizeof s_place_want);
    s_placelog_until = -1;
}

// Load batch test i: its script (parsed now: the fighter names are in the game's data) and trace.
static int load_test(int i)
{
    reset_test();
    free(s_script_text);
    s_script_text = slurp(s_batch[i].script);
    if (!s_script_text) { fprintf(stderr, "sm4sh probe: cannot read %s\n", s_batch[i].script); return 1; }
    if (parse_script()) { fprintf(stderr, "sm4sh probe: in %s\n", s_batch[i].script); return 1; }
    if (s_out) fclose(s_out);
    s_out = fopen(s_batch[i].out, "w");
    if (!s_out) { fprintf(stderr, "sm4sh probe: cannot write %s\n", s_batch[i].out); return 1; }
    if (s_systrace_auto) open_systrace(s_batch[i].out);
    if (s_fxlog_auto) open_fxlog(s_batch[i].out);
    s_max_ticks = s_batch[i].ticks;
    s_batch_i = i;
    fprintf(stderr, "[probe] batch test %d/%d: %s\n", i + 1, s_nbatch, s_batch[i].script);
    return 0;
}

static void advance_script(long tick)
{
    while (s_next_event < s_nevents && s_events[s_next_event].tick <= tick) {
        input_event *e = &s_events[s_next_event++];
        held_input *h = &s_held[e->port];
        h->buttons = e->buttons, h->pad = e->pad;
        h->sx = e->sx; h->sy = e->sy; h->cx = e->cx; h->cy = e->cy; h->l = e->l; h->r = e->r;
    }
}

// ---------------------------------------------------------------- fighters

static uint32_t fighter_base(void)
{
    uint32_t pool = r32(SM4SH_OBJPOOL_PTR);
    if (!is_mem2(pool)) return 0;
    uint32_t base = r32(pool + POOL_FIGHTER_BASE);
    return is_mem2(base) ? base : 0;
}

// A fighter slot is live once constructed: its slot index is set, its accessor points at itself
// and the modules we read exist.
static uint32_t fighter_at(uint32_t base, int slot)
{
    uint32_t f = base + (uint32_t)slot * SM4SH_FIGHTER_STRIDE;
    if (r32(f + FT_SLOT) != (uint32_t)slot || r32(f + FT_ACCESSOR_PTR) != f + FT_ACCESSOR) return 0;
    for (uint32_t off = ACC_POSTURE; off <= ACC_MOTION; off += 4)
        if (off != 0x10 && !is_mem2(r32(f + FT_ACCESSOR + off))) return 0;
    return f;
}

static uint32_t module(uint32_t f, uint32_t off) { return r32(f + FT_ACCESSOR + off); }

// ---------------------------------------------------------------- weapons (articles)
// Pool entry 1 holds the weapons: slot k at base + k * SM4SH_WEAPON_STRIDE, each a battle object
// like a fighter (id 0x10000000 | k << 16, kind, an embedded module accessor with the fighter's
// module offsets), in use while WP_LIVE reads 0x10000402.

static uint32_t weapon_capacity(void)
{
    uint32_t pool = r32(SM4SH_OBJPOOL_PTR);
    if (!SM4SH_WEAPON_STRIDE || !is_mem2(pool)) return 0;
    uint32_t n = r32(pool + POOL_WEAPON_BASE + 8);
    return n > 0x400 ? 0 : n;
}

static uint32_t weapon_at(int slot)
{
    uint32_t pool = r32(SM4SH_OBJPOOL_PTR);
    if (!SM4SH_WEAPON_STRIDE || !is_mem2(pool)) return 0;
    uint32_t base = r32(pool + POOL_WEAPON_BASE);
    if (!is_mem2(base)) return 0;
    uint32_t w = base + (uint32_t)slot * SM4SH_WEAPON_STRIDE;
    if (r32(w + WP_ID) != (0x10000000u | (uint32_t)slot << 16) || r32(w + WP_ACCESSOR_PTR) != w + WP_ACCESSOR) return 0;
    if (r32(w + WP_LIVE) != 0x10000402u) return 0;
    return w;
}

static uint32_t wmodule(uint32_t w, uint32_t off) { return r32(w + WP_ACCESSOR + off); }

// The trace's items (TRACE.md §2.2 "Smash 4"): the game's battle object id is its slot, reused, so
// the probe numbers weapons itself in the order it first sees them (every kind, the ones a sim may
// not model included: Fox's blaster gun). A weapon generated and removed within one tick is never
// seen and takes no number. Last tick's view is kept so a weapon removed by its hit (a laser) still
// names the hit's attacker.
static int weapon_owner(uint32_t w)
{
    uint32_t id = r32(wmodule(w, ACC_POSTURE) + WP_POS_OWNER_ID);
    return (id >> 28) == 0 ? (int)((id >> 16) & 0xFF) : -1;
}

static uint32_t weapon_addr(int slot)
{
    uint32_t pool = r32(SM4SH_OBJPOOL_PTR);
    return is_mem2(pool) ? r32(pool + POOL_WEAPON_BASE) + (uint32_t)slot * SM4SH_WEAPON_STRIDE : 0;
}

// Once a tick, before the events: new weapons get the next number, removed ones stay listed (not
// live) for this tick's events.
static void scan_weapons(void)
{
    int n = 0;
    for (int i = 0; i < s_nwp_order; i++)
        if (s_wp[s_wp_order[i]].live) s_wp_order[n++] = s_wp_order[i];   // drop last tick's removals
    s_nwp_order = n;
    uint32_t cap = weapon_capacity();
    for (uint32_t slot = 0; slot < cap && slot < MAX_WEAPONS; slot++) {
        wp_track *t = &s_wp[slot];
        uint32_t w = weapon_at((int)slot);
        t->seen = t->live;
        if (!w) { t->live = 0; continue; }
        uint32_t kind = r32(w + WP_KIND);
        if (!t->live || t->kind != kind) {
            if (t->live) {   // the slot was reused within the tick: the old one ended
                for (int i = 0; i < s_nwp_order; i++)
                    if (s_wp_order[i] == (int)slot) { memmove(&s_wp_order[i], &s_wp_order[i + 1], (size_t)(s_nwp_order - i - 1) * sizeof(int)); s_nwp_order--; break; }
            }
            t->id = s_wp_serial++;
            t->kind = kind;
            s_wp_order[s_nwp_order++] = (int)slot;
        }
        t->live = 1;
    }
}

static void finish_weapons(void)
{
    for (int i = 0; i < s_nwp_order; i++) {
        wp_track *t = &s_wp[s_wp_order[i]];
        if (t->live) t->owner = weapon_owner(weapon_at(s_wp_order[i]));
    }
}

static const char *weapon_kind_name(uint32_t kind)
{
    switch (kind) {
    case 0x1A: return "fox_blaster";
    case 0x1B: return "fox_blaster_bullet";
    }
    return NULL;
}

static void write_hitbox_slots(FILE *o, uint32_t slots, uint32_t nslots);

// The item pool (pool entry 4: Link's and Toon Link's bombs, Peach's turnips, the stage's and the match's items), S4-30. Objects
// 0x40000000 | slot << 16 | ..., kind at +4, "in use" 0x10000402 at +0x1C like a weapon's, the module accessor behind the pointer at
// +0xC (its module offsets are the fighters': posture +0x18, status +0x20, motion +0x44 in v304). The stride is found at run time
// (the next slot's id word). Listed after the weapons with ids 1000 + n (so the weapons' numbering is unchanged) and the kind the
// game gives them; the owner is the posture module's owner id as for weapons.

static uint32_t item_base(void)
{
    uint32_t pool = r32(SM4SH_OBJPOOL_PTR);
    if (!POOL_WEAPON_BASE || !is_mem2(pool)) return 0;
    uint32_t b = r32(pool + POOL_FIGHTER_BASE + 4 * POOL_ENTRY_STRIDE);
    return is_mem2(b) ? b : 0;
}

static uint32_t item_at(int slot)
{
    uint32_t b = item_base();
    if (!b) return 0;
    // (a slot past the pool's high-water mark was never used. The mark, not the live count: one live item may sit in a later slot, Pac-Man's
    // Bonus Fruit made again in the next slot at each change of kind while the one before is gone; the live count's test missed it, R8-S4-PACFRUIT)
    if (slot && (int)(r32(r32(SM4SH_OBJPOOL_PTR) + POOL_ITEM_COUNTS) & 0xFFFFu) < slot) return 0;   // (a count or the last index: either way)
    if (slot && !s_it_stride) {   // the next slot's id word (slot 0 needs no stride)
        for (uint32_t off = 0x40; off < 0x20000; off += 4)
            if ((r32(b + off) & 0xFFFF0000u) == 0x40010000u) { s_it_stride = off; break; }
        if (!s_it_stride) return 0;
    }
    uint32_t it = b + (uint32_t)slot * s_it_stride;
    // (the id word's low half counts the slot's uses: a slot used again, the Ray Gun's second shot or the second Bob-omb, reads 0x4001_0001;
    // matching the whole word missed every item after a slot's first: PB-W-S4-ITEMS3, item_raygun_fox 1239, item_bombhei_walk 1714)
    if ((r32(it) & 0xFFFF0000u) != (0x40000000u | (uint32_t)slot << 16) || r32(it + 0x1C) != 0x10000402u) return 0;
    return it;
}

static void dump_pool_items(FILE *o, int *first)
{
    for (int slot = 0; slot < IT_MAX; slot++) {
        uint32_t it = item_at(slot);
        if (!it) { s_it[slot].live = 0; continue; }
        uint32_t kind = r32(it + 4);
        if (!s_it[slot].live || s_it[slot].kind != kind) { s_it[slot].id = 1000 + s_it_serial++; s_it[slot].kind = kind; }
        s_it[slot].live = 1;
        uint32_t acc = r32(it + 0xC);
        if (!is_mem2(acc)) continue;
        uint32_t po = r32(acc + ACC_POSTURE), st = r32(acc + ACC_STATUS), mo = r32(acc + ACC_MOTION);
        if (!is_mem2(po) || !is_mem2(st) || !is_mem2(mo)) continue;
        uint32_t oid = r32(po + WP_POS_OWNER_ID);
        fprintf(o, "%s{\"id\":%u,\"kind\":%u,\"owner\":%d,\"state\":%d", *first ? ",\"items\":[" : ",", s_it[slot].id, kind,
                (oid >> 28) == 0 ? (int)((oid >> 16) & 0xFF) : -1, (int32_t)r32(st + ST_KIND));
        *first = 0;
        jf(o, "anim_frame", rf(mo + MO_FRAME));
        write_vec(o, "pos", po + POS_POS, 3);
        jf(o, "facing", rf(po + POS_LR));
        fprintf(o, ",\"ground\":%s,\"x\":{\"sm4sh.pool\":%d,\"sm4sh.motion\":%d,\"sm4sh.situation\":%d", r32(st + ST_SITUATION) == 0 ? "true" : "false",
                slot, (int32_t)r32(mo + MO_KIND), (int32_t)r32(st + ST_SITUATION));
        write_vec(o, "sm4sh.prev_pos", po + POS_PREV_POS, 3);
        fputs("}}", o);
    }
}

static void dump_items(FILE *o)
{
    int first = 1;
    for (int i = 0; i < s_nwp_order; i++) {
        int slot = s_wp_order[i];
        wp_track *t = &s_wp[slot];
        if (!t->live) continue;
        uint32_t w = weapon_at(slot);
        uint32_t po = wmodule(w, ACC_POSTURE), st = wmodule(w, ACC_STATUS), mo = wmodule(w, ACC_MOTION);
        uint32_t ki = wmodule(w, ACC_KINETIC), sp = wmodule(w, ACC_STOP), at = wmodule(w, ACC_ATTACK), wm = wmodule(w, 0x1C);
        fprintf(o, "%s{\"id\":%u,\"kind\":%u", first ? ",\"items\":[" : ",", t->id, t->kind);
        first = 0;
        if (weapon_kind_name(t->kind)) fprintf(o, ",\"kind_name\":\"%s\"", weapon_kind_name(t->kind));
        fprintf(o, ",\"owner\":%d,\"state\":%d", weapon_owner(w), (int32_t)r32(st + ST_KIND));
        jf(o, "anim_frame", rf(mo + MO_FRAME));
        write_vec(o, "pos", po + POS_POS, 3);
        write_vec(o, "vel", ki + KI_WEAPON_SPEED, 2);
        jf(o, "facing", rf(po + POS_LR));
        fprintf(o, ",\"ground\":%s", r32(st + ST_SITUATION) == 0 ? "true" : "false");
        fprintf(o, ",\"lifetime\":%d,\"hitlag\":%u", (int32_t)r32(w + WP_WORK_INT_INSTANCE + 4 * 4), r32(sp + SP_HITLAG));
        write_hitbox_slots(o, r32(at + AT_SLOTS), r32(at + AT_NSLOTS));
        fprintf(o, ",\"x\":{\"sm4sh.slot\":%d,\"sm4sh.motion\":%d,\"sm4sh.situation\":%d", slot, (int32_t)r32(mo + MO_KIND),
                (int32_t)r32(st + ST_SITUATION));
        write_vec(o, "sm4sh.prev_pos", po + POS_PREV_POS, 3);
        fprintf(o, ",\"sm4sh.work_int\":[%d,%d,%d,%d,%d,%d]", (int32_t)r32(w + WP_WORK_INT_INSTANCE),
                (int32_t)r32(w + WP_WORK_INT_INSTANCE + 4), (int32_t)r32(w + WP_WORK_INT_INSTANCE + 8),
                (int32_t)r32(w + WP_WORK_INT_INSTANCE + 12), (int32_t)r32(w + WP_WORK_INT_INSTANCE + 16),
                (int32_t)r32(w + WP_WORK_INT_INSTANCE + 20));
        fprintf(o, ",\"sm4sh.spawner\":%d,\"sm4sh.attack\":{\"active\":%u,\"hit_tick\":%u,\"hit_all\":%u}", (int32_t)r32(wm + WP_SPAWNER),
                r32(at + AT_ACTIVE), r32(at + AT_HIT_TICK), r32(at + AT_HIT_ALL));
        uint32_t rb = r32(wm + WP_REFLECTED_BY);
        if ((rb >> 28) == 0) fprintf(o, ",\"sm4sh.reflected_by\":%d,\"sm4sh.reflect_mul\":[%.9g,%.9g]", (int)((rb >> 16) & 0xFF),
                                     rf(wm + WP_REFLECT_MUL), rf(wm + WP_REFLECT_MUL + 4));
        fputs("}}", o);
    }
    dump_pool_items(o, &first);
    if (!first) fputc(']', o);
}

// ---------------------------------------------------------------- RNG

// sead::Random (xorshift128). The game inlines it everywhere, so calls can't be hooked by
// function; instead the probe steps each state forward from last tick's value until it meets
// this tick's, which yields the exact sequence of values drawn (the sites stay unknown).
static uint32_t xs_next(uint32_t s[4])
{
    uint32_t t = s[0] ^ (s[0] << 11);
    s[0] = s[1]; s[1] = s[2]; s[2] = s[3];
    s[3] = s[3] ^ (s[3] >> 19) ^ t ^ (t >> 8);
    return s[3];
}

static void rng_read(uint32_t out[SM4SH_RNG_COUNT][4])
{
    for (int i = 0; i < SM4SH_RNG_COUNT; i++)
        for (int k = 0; k < 4; k++) out[i][k] = r32(SM4SH_RNG_BASE + 16 * i + 4 * k);
}

#define RNG_MAX_LOGGED 256
#define RNG_MAX_STEPS 200000

static void write_rng(FILE *o)
{
    uint32_t now[SM4SH_RNG_COUNT][4];
    rng_read(now);
    fputs(",\"rng\":[", o);
    int first = 1;
    for (int i = 0; i < SM4SH_RNG_COUNT && s_rng_valid; i++) {
        uint32_t s[4];
        memcpy(s, s_rng_prev[i], sizeof s);
        uint32_t vals[RNG_MAX_LOGGED];
        long n = 0;
        while (memcmp(s, now[i], sizeof s) && n < RNG_MAX_STEPS) {
            uint32_t v = xs_next(s);
            if (n < RNG_MAX_LOGGED) vals[n] = v;
            n++;
        }
        if (n == RNG_MAX_STEPS) { // reseeded or out of reach: report the new state instead
            fprintf(o, "%s{\"site\":\"sead_random%d\",\"reseed\":[%u,%u,%u,%u]}", first ? "" : ",", i,
                    now[i][0], now[i][1], now[i][2], now[i][3]);
            first = 0;
            continue;
        }
        if (n > RNG_MAX_LOGGED) {
            fprintf(o, "%s{\"site\":\"sead_random%d\",\"count\":%ld}", first ? "" : ",", i, n);
            first = 0;
            continue;
        }
        for (long k = 0; k < n; k++) {
            fprintf(o, "%s{\"site\":\"sead_random%d\",\"value\":%u}", first ? "" : ",", i, vals[k]);
            first = 0;
        }
    }
    fputc(']', o);
    memcpy(s_rng_prev, now, sizeof now);
    s_rng_valid = 1;
}

static void seed_rng(void)
{
    // All three generators get sead::Random::init's derivation (as in the scene factory
    // 0x02EC4EF0) of seed, seed+1, seed+2. RNG 0 is the one battles draw from; it is seeded at
    // boot from the clock and never again, so without this no two runs match.
    for (int i = 0; i < SM4SH_RNG_COUNT; i++) {
        uint32_t x = s_seed + (uint32_t)i;
        for (int k = 0; k < 4; k++) {
            x = (x ^ (x >> 30)) * 0x6C078965u + (uint32_t)k;
            w32(SM4SH_RNG_BASE + 16 * i + 4 * k, x);
        }
    }
}

// ---------------------------------------------------------------- trace

static void jf(FILE *o, const char *key, float v) { fprintf(o, ",\"%s\":%.9g", key, v); }

static void write_vec(FILE *o, const char *key, uint32_t a, int n)
{
    fprintf(o, ",\"%s\":[", key);
    for (int i = 0; i < n; i++) fprintf(o, "%s%.9g", i ? "," : "", rf(a + 4 * i));
    fputc(']', o);
}

static const char *status_name(int s)
{
    // Only ids seen in this game doing what the name says (ADDRESSES.md, "status ids"); the
    // names are the community ones, which follow Ultimate's FIGHTER_STATUS_KIND_* order.
    switch (s) {
    case 0x00: return "Wait";
    case 0x01: return "Walk";
    case 0x03: return "Dash";
    case 0x04: return "Run";
    case 0x05: return "RunBrake";
    case 0x06: return "Turn";
    case 0x07: return "TurnDash";
    case 0x0A: return "JumpSquat";
    case 0x0B: return "Jump";
    case 0x0C: return "JumpAerial";
    case 0x0F: return "FallAerial";
    case 0x11: return "Squat";
    case 0x12: return "SquatWait";
    case 0x15: return "SquatRv";
    case 0x16: return "Landing";
    case 0x17: return "LandingLight";
    }
    return NULL;
}

static void write_v3(FILE *o, float x, float y, float z) { fprintf(o, "[%.9g,%.9g,%.9g]", x, y, z); }

// Hit state (TRACE.md §2.1): active hitboxes, hurtboxes, body status, shield. ADDRESSES.md says
// how each field was established; fields not listed there are not logged.
// Active hitbox slots (those with a collision object): a fighter's at FT_HITBOX, a weapon's where its
// attack module points.
static void write_hitbox_slots(FILE *o, uint32_t slots, uint32_t nslots)
{
    fputs(",\"hitboxes\":[", o);
    int first = 1;
    for (uint32_t k = 0; is_mem2(slots) && k < nslots && k < HITBOX_SLOTS; k++) {
        uint32_t rec = slots + HITBOX_STRIDE * k, co = r32(rec + HB_COLL);
        if (!is_mem2(co)) continue;
        fprintf(o, "%s{\"id\":%u,\"bone\":%u,\"pos\":", first ? "" : ",", k, r32(rec + HB_BONE) >> 16);
        first = 0;
        write_v3(o, rf(co + CO_POS), rf(co + CO_POS + 4), rf(co + CO_POS + 8));
        fprintf(o, ",\"size\":%.9g,\"damage\":%.9g,\"angle\":%u,\"kbg\":%u,\"bkb\":%u,\"wkb\":%u", rf(rec + HB_SIZE),
                rf(rec + HB_DAMAGE), r32(rec + HB_ANGLE), r32(rec + HB_KBG), r32(rec + HB_BKB), r32(rec + HB_WKB));
        fprintf(o, ",\"x\":{\"sm4sh.radius\":%.9g", rf(co + CO_RADIUS));
        write_vec(o, "sm4sh.sweep", co + CO_VEC, 3);
        if (HB_W40) {   // the slot's other words (ADDRESSES.md "Hitbox slot words"): the ACMD hitbox's trip, hitlag and SDI
                        // multipliers, element, ground / air, sound level and kind, attack type; the rest raw
            uint32_t w40 = r32(rec + HB_W40), w44 = r32(rec + HB_W44), w54 = r32(rec + HB_W54);
            jf(o, "sm4sh.trip", rf(rec + HB_TRIP));
            jf(o, "sm4sh.hitlag_mul", rf(rec + HB_HITLAG_MUL));
            jf(o, "sm4sh.sdi_mul", rf(rec + HB_SDI_MUL));
            fprintf(o, ",\"sm4sh.ground_air\":%u,\"sm4sh.element\":%u,\"sm4sh.sfx_level\":%u,\"sm4sh.sfx\":%u,\"sm4sh.type\":%u",
                    w40 >> 24, w40 & 0xFF, w44 >> 24, (w44 >> 16) & 0xFF, (w54 >> 16) & 0xFF);
            // the ACMD Clang, Rebound and Direct arguments (claim sm4sh.hit.slot-words)
            fprintf(o, ",\"sm4sh.clang\":%u,\"sm4sh.rebound\":%u,\"sm4sh.direct\":%u", (w44 >> 8) & 0xFF, w44 & 0xFF, r32(rec + HB_W4C) >> 24);
            fprintf(o, ",\"sm4sh.words\":[%u,%u,%u,%u,%u,%u,%u]", w40, w44, r32(rec + HB_W48), r32(rec + HB_W4C), w54,
                    r32(rec + HB_W6C), r32(rec + HB_W70));
        }
        fputs("}}", o);
    }
    fputc(']', o);
}

static void dump_hits(FILE *o, uint32_t f)
{
    write_hitbox_slots(o, f + FT_HITBOX, HITBOX_SLOTS);
    fputs(",\"hurtboxes\":[", o);
    for (int i = 0; i < HURT_MAX; i++) {
        uint32_t co = r32(f + FT_HURT_LIST + 4 * (uint32_t)i), d = f + FT_HURT_DESC + HURT_DESC_STRIDE * (uint32_t)i;
        if (!is_mem2(co)) break;
        float ax = rf(co + CO_POS), ay = rf(co + CO_POS + 4), az = rf(co + CO_POS + 8);
        fprintf(o, "%s{\"id\":%d,\"bone\":%u,\"shape\":\"capsule\",\"a\":", i ? "," : "", i, r32(d + HD_BONE));
        write_v3(o, ax, ay, az);
        fputs(",\"b\":", o);
        write_v3(o, ax + rf(co + CO_VEC), ay + rf(co + CO_VEC + 4), az + rf(co + CO_VEC + 8));
        fprintf(o, ",\"size\":%.9g,\"x\":{\"sm4sh.part\":%u", rf(co + CO_RADIUS), r32(d + HD_W24));
        write_vec(o, "sm4sh.offset_a", d + HD_OFFSET_A, 3);
        write_vec(o, "sm4sh.offset_b", d + HD_OFFSET_B, 3);
        fputs("}}", o);
    }
    uint32_t hs = r32(module(f, ACC_HIT) + HT_STATUS);
    fprintf(o, "],\"body\":{\"state\":\"%s\"", hs == 0 ? "normal" : hs == 2 ? "intangible" : "other");
    // the timed whole-body states (a ledge catch's intangibility, the rebirth's invincibility): frames left
    if (FT_XLU_FRAMES) fprintf(o, ",\"intangible\":%u,\"invincible\":%u", r32(f + FT_XLU_FRAMES), r32(f + FT_INVINCIBLE_FRAMES));
    fprintf(o, ",\"x\":{\"sm4sh.status\":%u}}", hs);
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":%.9g,\"size\":%.9g}",
            r32(module(f, ACC_SHIELD) + SH_ACTIVE) ? "true" : "false", rf(f + FT_SHIELD_HP), rf(f + FT_SHIELD_SCALE));
}

// Events are found by comparing each tick with the last (the game's hit functions aren't hooked):
// the attack module's per-tick contact bits name the attacker and the kind of contact, the damage
// module's last-hit record (rewritten on every hit) and the percent name the victim.

static void write_events(FILE *o, uint32_t base)
{
    uint32_t fs[SM4SH_FIGHTER_SLOTS] = { 0 };
    int hit_by[SM4SH_FIGHTER_SLOTS], shield_by[SM4SH_FIGHTER_SLOTS], clank_by[SM4SH_FIGHTER_SLOTS];
    int nhit = 0, nshield = 0, nclank = 0, thrower = -1, st[SM4SH_FIGHTER_SLOTS];
    for (int s = 0; s < SM4SH_FIGHTER_SLOTS; s++) {
        fs[s] = fighter_at(base, s);
        if (!fs[s]) continue;
        uint32_t bits = r32(module(fs[s], ACC_ATTACK) + AT_HIT_TICK);
        if (bits & 1) clank_by[nclank++] = s;
        if (bits & 2) hit_by[nhit++] = s;
        if (bits & 4) shield_by[nshield++] = s;
        st[s] = (int32_t)r32(module(fs[s], ACC_STATUS) + ST_KIND);
        if (st[s] == SM4SH_STATUS_THROW) thrower = s;
    }
    int first = 1;
    // Clank: both attacks report a hitbox-vs-hitbox contact on the same tick (both then rebound).
    if (nclank == 2) {
        fprintf(o, ",\"events\":[{\"type\":\"clank\",\"attacker\":%d,\"victim\":%d}", clank_by[0], clank_by[1]);
        first = 0;
    }
    // Weapons (items): their attack modules' contact bits this tick, read from the object even when the
    // contact removed it (a laser ends on its hit). 8: a reflector turned it (the reflect event: the
    // owner before, the reflector as victim).
    int whit[MAX_WEAPONS], nwhit = 0;
    for (int i = 0; i < s_nwp_order && i < MAX_WEAPONS; i++) {
        int slot = s_wp_order[i];
        wp_track *t = &s_wp[slot];
        if (!t->live && !t->seen) continue;
        uint32_t w = weapon_addr(slot), bits = r32(wmodule(w, ACC_ATTACK) + AT_HIT_TICK);
        if (bits & 2) whit[nwhit++] = slot;
        if (bits & 8) {
            uint32_t rb = r32(wmodule(w, 0x1C) + WP_REFLECTED_BY);
            fprintf(o, "%s{\"type\":\"reflect\",\"attacker\":%d,\"attacker_item\":%u", first ? ",\"events\":[" : ",", t->owner, t->id);
            if ((rb >> 28) == 0) fprintf(o, ",\"victim\":%d", (int)((rb >> 16) & 0xFF));
            fputc('}', o);
            first = 0;
        }
    }
    // Grab: the grabber enters CatchPull and the grabbed fighter CapturePulled on the same tick.
    for (int s = 0; s < SM4SH_FIGHTER_SLOTS; s++) {
        if (!fs[s] || !s_prev[s].valid || st[s] != SM4SH_STATUS_CATCH_PULL || s_prev[s].status == st[s]) continue;
        for (int v = 0; v < SM4SH_FIGHTER_SLOTS; v++)
            if (fs[v] && v != s && st[v] == SM4SH_STATUS_CAPTURE_PULLED && s_prev[v].status != st[v]) {
                fprintf(o, "%s{\"type\":\"grab\",\"attacker\":%d,\"victim\":%d}", first ? ",\"events\":[" : ",", s, v);
                first = 0;
            }
    }
    for (int s = 0; s < SM4SH_FIGHTER_SLOTS; s++) {
        uint32_t f = fs[s];
        if (!f) { s_prev[s].valid = 0; continue; }
        uint32_t dm = module(f, ACC_DAMAGE), sp = module(f, ACC_STOP);
        float pct = rf(f + FT_PERCENT);
        uint32_t lag = r32(sp + SP_HITLAG);
        const uint8_t *rec = G(dm + DM_KNOCKBACK);
        ft_prev *pv = &s_prev[s];
        if (pv->valid) {
            // attacker: the only fighter whose attack reported this kind of contact this tick
            int attacker = nhit == 1 && hit_by[0] != s ? hit_by[0] : -1;
            int thrown = pv->status == SM4SH_STATUS_THROWN && thrower >= 0 && thrower != s;
            if (thrown && attacker < 0) attacker = thrower;
            // no fighter hit anyone: the one weapon that did (its owner is the attacker)
            int item_slot = -1;
            uint32_t aslots = attacker >= 0 ? fs[attacker] + FT_HITBOX : 0, anslots = HITBOX_SLOTS;
            if (attacker < 0 && nhit == 0) {
                for (int i = 0; i < nwhit; i++)
                    if (s_wp[whit[i]].owner != s) item_slot = item_slot < 0 ? whit[i] : -2;
                if (item_slot >= 0) {
                    uint32_t at = wmodule(weapon_addr(item_slot), ACC_ATTACK);
                    attacker = s_wp[item_slot].owner;
                    aslots = r32(at + AT_SLOTS);
                    anslots = r32(at + AT_NSLOTS);
                }
            }
            if (memcmp(rec, pv->dmg, DM_RECORD_SIZE) || pct > pv->percent) {
                // The contact point the damage module keeps is the centre of the hitbox that hit
                // (bit for bit), which names the hitbox. For an extended (capsule) hitbox it is a
                // point on the segment centre .. centre + CO_VEC instead (v304's Mario forward
                // smash hitbox 0): the hitbox whose segment passes through it.
                int hb = -1;
                float best = 1e-3f;
                // A flinchless hit (Smash 4's lasers) adds damage without writing the damage module's
                // record: the event's damage is then the percent added, its hitlag the stop's, its
                // hitbox the attacking item's one active hitbox.
                int norec = item_slot >= 0 && !memcmp(rec, pv->dmg, DM_RECORD_SIZE);
                if (norec) {
                    for (uint32_t k = 0; is_mem2(aslots) && k < anslots && k < HITBOX_SLOTS; k++)
                        if (is_mem2(r32(aslots + HITBOX_STRIDE * k + HB_COLL))) hb = hb < 0 ? (int)k : -2;
                    if (hb < 0) hb = -1;
                }
                for (int k = 0; attacker >= 0 && is_mem2(aslots) && k < (int)anslots && k < HITBOX_SLOTS; k++) {
                    uint32_t co = r32(aslots + HITBOX_STRIDE * (uint32_t)k + HB_COLL);
                    if (!is_mem2(co)) continue;
                    if (!memcmp(G(co + CO_POS), G(dm + DM_POS), 12)) { hb = k; break; }
                    float d[3], v[3], vv = 0, dv = 0, e = 0;
                    for (int i = 0; i < 3; i++) {
                        d[i] = rf(dm + DM_POS + 4 * i) - rf(co + CO_POS + 4 * i);
                        v[i] = rf(co + CO_VEC + 4 * i);
                        vv += v[i] * v[i], dv += d[i] * v[i];
                    }
                    float t = vv > 0 ? dv / vv : 0;
                    if (t < 0 || t > 1) continue;
                    for (int i = 0; i < 3; i++) e += (d[i] - t * v[i]) * (d[i] - t * v[i]);
                    if (e < best * best) { best = e > 0 ? __builtin_sqrtf(e) : 0; hb = k; }
                }
                fprintf(o, "%s{\"type\":\"hit\"", first ? ",\"events\":[" : ",");
                first = 0;
                if (attacker >= 0) fprintf(o, ",\"attacker\":%d", attacker);
                if (item_slot >= 0) fprintf(o, ",\"attacker_item\":%u", s_wp[item_slot].id);
                fprintf(o, ",\"victim\":%d", s);
                if (hb >= 0) fprintf(o, ",\"hitbox\":%d", hb);
                fprintf(o, ",\"damage\":%.9g%s}", norec ? pct - pv->percent : rf(dm + DM_DAMAGE), thrown ? ",\"source\":\"throw\"" : "");
                uint32_t en = r32(module(f, ACC_KINETIC) + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * 4);
                fprintf(o, ",{\"type\":\"damage\"%s", thrown ? ",\"source\":\"throw\"" : "");
                if (attacker >= 0) fprintf(o, ",\"attacker\":%d", attacker);
                if (item_slot >= 0) fprintf(o, ",\"attacker_item\":%u", s_wp[item_slot].id);
                fprintf(o, ",\"victim\":%d,\"damage\":%.9g,\"knockback\":%.9g,\"hitlag\":%u", s, norec ? pct - pv->percent : rf(dm + DM_DAMAGE),
                        norec ? 0.0f : rf(dm + DM_KNOCKBACK), norec ? lag : r32(dm + DM_HITLAG));
                // (an item's hit: the weapon's own stop, not its owner's)
                uint32_t astop = item_slot >= 0 ? wmodule(weapon_addr(item_slot), ACC_STOP) : attacker >= 0 ? module(fs[attacker], ACC_STOP) : 0;
                uint32_t aatk = item_slot >= 0 ? wmodule(weapon_addr(item_slot), ACC_ATTACK) : attacker >= 0 ? module(fs[attacker], ACC_ATTACK) : 0;
                if (attacker >= 0) fprintf(o, ",\"hitlag_attacker\":%u", r32(astop + SP_HITLAG_ATTACK));
                fprintf(o, ",\"hitstun\":%u,\"launch\":[%.9g,%.9g]", r32(f + FT_HITSTUN), rf(en + EN_SPEED), rf(en + EN_SPEED + 4));
                fprintf(o, ",\"x\":{\"sm4sh.percent_delta\":%.9g,\"sm4sh.hitstun_f\":%.9g,"
                           "\"sm4sh.lr\":%.9g,\"sm4sh.w70\":%u,\"sm4sh.w74\":%u",
                        pct - pv->percent, rf(dm + DM_HITSTUN), rf(dm + DM_LR), r32(dm + DM_W70), r32(dm + DM_W74));
                write_vec(o, "sm4sh.contact", dm + DM_POS, 3);
                if (attacker >= 0) fprintf(o, ",\"sm4sh.stale_mul\":%.9g", rf(aatk + AT_STALE));
                fputs(",\"read\":\"tick_end\"}}", o);
                uint32_t po = module(f, ACC_POSTURE);
                pv->hit_pos[0] = rf(po + POS_POS);
                pv->hit_pos[1] = rf(po + POS_POS + 4);
            } else if (pv->lag && !lag && r32(f + FT_HITSTUN)) {
                // Hitlag just ended: the launch the game actually applies (after DI) and the stick it
                // saw, and how far smash DI moved the fighter during hitlag.
                uint32_t en = r32(module(f, ACC_KINETIC) + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * 4);
                uint32_t src = r32(module(f, ACC_CONTROL) + CT_SOURCE), po = module(f, ACC_POSTURE);
                fprintf(o, "%s{\"type\":\"launch\",\"victim\":%d,\"hitstun\":%u,\"launch\":[%.9g,%.9g]",
                        first ? ",\"events\":[" : ",", s, r32(f + FT_HITSTUN), rf(en + EN_SPEED), rf(en + EN_SPEED + 4));
                first = 0;
                if (is_mem2(src)) fprintf(o, ",\"di\":[%.9g,%.9g]", rf(src + SRC_STICK), rf(src + SRC_STICK + 4));
                fprintf(o, ",\"sdi\":[%.9g,%.9g]}", rf(po + POS_PREV_POS) - pv->hit_pos[0], rf(po + POS_PREV_POS + 4) - pv->hit_pos[1]);
            } else if (nshield && lag && !pv->lag && r32(module(f, ACC_SHIELD) + SH_ACTIVE)) {
                int sattacker = nshield == 1 && shield_by[0] != s ? shield_by[0] : -1;
                fprintf(o, "%s{\"type\":\"shield\"", first ? ",\"events\":[" : ",");
                first = 0;
                if (sattacker >= 0) fprintf(o, ",\"attacker\":%d", sattacker);
                fprintf(o, ",\"victim\":%d,\"hitlag\":%u", s, lag);
                if (sattacker >= 0) {
                    uint32_t sat = module(fs[sattacker], ACC_ATTACK);
                    fprintf(o, ",\"hitlag_attacker\":%u,\"x\":{\"sm4sh.attacker_shield_push\":%.9g,\"sm4sh.stale_mul\":%.9g}",
                            r32(module(fs[sattacker], ACC_STOP) + SP_HITLAG), rf(sat + AT_SHIELD_PUSH), rf(sat + AT_STALE));
                }
                fputc('}', o);
            }
        }
        pv->valid = 1;
        pv->percent = pct;
        memcpy(pv->dmg, rec, DM_RECORD_SIZE);
        pv->lag = lag;
        pv->status = st[s];
    }
    if (!first) fputc(']', o);
}

// The status module's units record (ST_UNITS: ADDRESSES.md "Status units"): unit k's address, 0 when the record is not
// there (v16, or the vtable word does not match).
static uint32_t status_unit(uint32_t st, uint32_t k)
{
    if (!ST_UNITS) return 0;
    uint32_t rec = st + ST_UNITS;
    if (r32(rec) != SM4SH_STATUS_UNITS_VT) return 0;
    uint32_t u = r32(rec + SU_ARRAY + 8 * k);
    return is_mem2(u) ? u : 0;
}

static void dump_fighter(FILE *o, uint32_t f, int *first)
{
    int kind = (int32_t)r32(f + FT_KIND);
    uint32_t po = module(f, ACC_POSTURE), st = module(f, ACC_STATUS), mo = module(f, ACC_MOTION);
    uint32_t ki = module(f, ACC_KINETIC), ct = module(f, ACC_CONTROL), sp = module(f, ACC_STOP);
    uint32_t src = r32(ct + CT_SOURCE);
    fprintf(o, "%s{\"port\":%u", *first ? "" : ",", r32(f + FT_SLOT));
    *first = 0;
    const char *name = kind_name(kind);
    if (name) fprintf(o, ",\"char\":\"%s\"", name);
    int status = (int32_t)r32(st + ST_KIND);
    fprintf(o, ",\"state\":%d", status);
    if (status_name(status)) fprintf(o, ",\"state_name\":\"%s\"", status_name(status));
    // the game's status counter: ticks since the status began, hitlag included (0 on the tick it changed)
    uint32_t u_frame = status_unit(st, SU_FRAME_UNIT), u_prev = status_unit(st, SU_PREV_UNIT);
    if (u_frame) fprintf(o, ",\"state_frame\":%u", r32(u_frame + SU_FRAME));
    jf(o, "anim_frame", rf(mo + MO_FRAME));
    jf(o, "anim_rate", rf(mo + MO_RATE));
    write_vec(o, "pos", po + POS_POS, 3);
    jf(o, "facing", rf(po + POS_LR));
    int situation = (int32_t)r32(st + ST_SITUATION);
    fprintf(o, ",\"ground\":%s", situation == 0 ? "true" : "false");
    fputs(",\"vel\":{", o);
    for (int e = 0; e < KI_ENERGY_COUNT; e++) {
        uint32_t en = r32(ki + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * e);
        fprintf(o, "%s\"energy%d\":[%.9g,%.9g]", e ? "," : "", e, rf(en + EN_SPEED), rf(en + EN_SPEED + 4));
    }
    fputc('}', o);
    fprintf(o, ",\"jumps_used\":%u", r32(f + FT_JUMPS_USED));
    jf(o, "percent", rf(f + FT_PERCENT));
    // Hitlag frames left: the stop module keeps the victim's (and a shield hit's, both sides)
    // and the attacker's after hitting a fighter in separate counters; either freezes the fighter.
    uint32_t lag = r32(sp + SP_HITLAG), lag_attack = r32(sp + SP_HITLAG_ATTACK);
    fprintf(o, ",\"hitlag\":%u,\"hitstun\":%u", lag ? lag : lag_attack, r32(f + FT_HITSTUN));
    if (is_mem2(src))
        fprintf(o, ",\"stick\":[%.9g,%.9g],\"buttons\":%u", rf(src + SRC_STICK), rf(src + SRC_STICK + 4), r32(src + SRC_BUTTONS));
    // Bone-driven collision positions differ slightly between runs during the entrance and while
    // the first idle animation blends out of it (up to ~36 ticks, legs only, < 1e-4 units), so the
    // boxes are logged from BOX_SETTLE ticks after the fighter left its entrance.
    uint32_t slot = r32(f + FT_SLOT);
    if (slot < MAX_PORTS && s_in_play[slot] && s_tick >= s_in_play_tick[slot] + BOX_SETTLE) dump_hits(o, f);
    // the reflector (Fox's SpecialLw loop), while it is up: its module's flags (bit 24 up, bit 16 the tick
    // it turned something). Its shape isn't read.
    if (ACC_REFLECTOR) {
        uint32_t rm = module(f, ACC_REFLECTOR), fl = r32(rm + RF_FLAGS);
        if (fl & 0x01000000u) fprintf(o, ",\"reflect\":{\"active\":true,\"x\":{\"sm4sh.status\":%u,\"sm4sh.flags\":%u}}", r32(rm + RF_STATUS), fl);
    }
    uint32_t at = module(f, ACC_ATTACK);
    fprintf(o, ",\"x\":{\"sm4sh.kind\":%d,\"sm4sh.situation\":%d,\"sm4sh.motion\":%d", kind, situation, (int32_t)r32(mo + MO_KIND));
    jf(o, "sm4sh.motion_end_frame", rf(mo + MO_END_FRAME));
    write_vec(o, "sm4sh.prev_pos", po + POS_PREV_POS, 3);    if (is_mem2(src)) write_vec(o, "sm4sh.cstick", src + SRC_CSTICK, 2);
    fprintf(o, ",\"sm4sh.hitlag_victim\":%u,\"sm4sh.hitlag_attack\":%u", lag, lag_attack);
    if (FT_WORK_INT_INSTANCE) {
        // the ledge's and the rebirth's work variables (research/sm4sh claims sm4sh.cliff.*, sm4sh.rebirth.*):
        // instance int 0x55 the frames in the air, int 3 the ledge regrab lockout, flag 0x59 "the next catch
        // is intangible"; status ints 2..4 (CliffWait's frames left, Rebirth's descent and platform frames)
        uint32_t fl = r32(f + FT_WORK_FLAG_INSTANCE + 4 * (0x59 / 32));
        fprintf(o, ",\"sm4sh.air_frames\":%d,\"sm4sh.cliff_no_catch\":%d,\"sm4sh.cliff_xlu\":%u",
                (int32_t)r32(f + FT_WORK_INT_INSTANCE + 4 * 0x55), (int32_t)r32(f + FT_WORK_INT_INSTANCE + 4 * 3),
                (fl >> (0x59 % 32)) & 1);
        fprintf(o, ",\"sm4sh.status_int\":[%d,%d,%d]", (int32_t)r32(f + FT_WORK_INT_STATUS + 8),
                (int32_t)r32(f + FT_WORK_INT_STATUS + 12), (int32_t)r32(f + FT_WORK_INT_STATUS + 16));
    }
    if (FT_WORK_FLOAT_INSTANCE) {
        // the fighters' meters (PB-W-S4-METERS, claims sm4sh.meter.*): instance float 0x2F (Little Mac's power meter, Cloud's Limit gauge)
        // and instance flags 0x78 (the meter is full: Cloud's Limit) and 0x7A
        uint32_t fl = r32(f + FT_WORK_FLAG_INSTANCE + 4 * (0x78 / 32));
        fprintf(o, ",\"sm4sh.meter\":%.9g,\"sm4sh.meter_full\":%u", rf(f + FT_WORK_FLOAT_INSTANCE + 4 * 0x2F), (fl >> (0x78 % 32)) & 1);
    }
    if (KI_TYPE) {   // the kinetic module's current type, and which of the eight energies are enabled (bit i = energy i)
        uint32_t en_on = 0;
        for (int e = 0; e < KI_ENERGY_COUNT; e++)
            if ((r32(r32(ki + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * e) + EN_ENABLED) >> 24) & 1) en_on |= 1u << e;
        fprintf(o, ",\"sm4sh.kinetic_type\":%d,\"sm4sh.energy_enabled\":%u", (int32_t)r32(ki + KI_TYPE), en_on);
    }
    if (u_prev) fprintf(o, ",\"sm4sh.prev_state\":%d", (int32_t)r32(u_prev + SU_PREV));
    fprintf(o, ",\"sm4sh.attack\":{\"active\":%u,\"count\":%u,\"hit_tick\":%u,\"hit_all\":%u", r32(at + AT_ACTIVE),
            r32(at + AT_COUNT), r32(at + AT_HIT_TICK), r32(at + AT_HIT_ALL));
    if (AT_HIT_KINDS && is_mem2(at)) {   // the contact kinds this attack has made so far (the game byte array behind AT_HIT_ALL: index 1 fighter)
        fputs(",\"kinds\":[", o);
        int n = 0;
        for (uint32_t s = 0; s < SM4SH_FIGHTER_SLOTS; s++)
            if (G(at + AT_HIT_KINDS)[s]) fprintf(o, "%s%u", n++ ? "," : "", s);
        fputc(']', o);
    }
    fprintf(o, ",\"stale_mul\":%.9g,\"shield_push\":%.9g}", rf(at + AT_STALE), rf(at + AT_SHIELD_PUSH));
    fputs("}}", o);
}

static void dump_raw(long tick, uint32_t base)
{
    for (int slot = 0; slot < SM4SH_FIGHTER_SLOTS; slot++) {
        uint32_t f = fighter_at(base, slot);
        if (!f) continue;
        uint32_t hdr[3] = { (uint32_t)tick, (uint32_t)slot, 0 };
        fwrite(hdr, 4, 3, s_raw);
        fwrite(G(f), 1, SM4SH_FIGHTER_STRIDE, s_raw);
        for (uint32_t off = 8; off < 0xC4; off += 4) {
            uint32_t m = r32(f + FT_ACCESSOR + off);
            static const uint8_t zero[0x400];
            fwrite(is_mem2(m) ? G(m) : zero, 1, 0x400, s_raw);
        }
        uint32_t ki = module(f, ACC_KINETIC);
        for (int e = 0; e < KI_ENERGY_COUNT; e++) {
            static const uint8_t zero[0x80];
            uint32_t en = r32(ki + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * e);
            fwrite(is_mem2(en) ? G(en) : zero, 1, 0x80, s_raw);
        }
        // the ground module's collision objects (research: the ground-collision shape), 0x200 bytes each at the
        // pointers it holds at these offsets (v304)
        static const uint32_t gptr[8] = { 0x8C, 0xA8, 0x134, 0x138, 0x174, 0x178, 0x190, 0x198 };
        uint32_t gm = module(f, ACC_GROUND);
        for (int k = 0; k < 8; k++) {
            static const uint8_t zero[0x200];
            uint32_t p = is_mem2(gm) ? r32(gm + gptr[k]) : 0;
            fwrite(is_mem2(p) ? G(p) : zero, 1, 0x200, s_raw);
        }
        // ... and the objects the collision object (+0x134's) points at
        static const uint32_t cptr[8] = { 0x8, 0xC, 0x1AC, 0x1BC, 0x1CC, 0x1DC, 0x1EC, 0x1FC };
        uint32_t co = is_mem2(gm) ? r32(gm + 0x134) : 0;
        for (int k = 0; k < 8; k++) {
            static const uint8_t zero[0x200];
            uint32_t p = is_mem2(co) ? r32(co + cptr[k]) : 0;
            fwrite(is_mem2(p) ? G(p) : zero, 1, 0x200, s_raw);
        }
    }
    // live weapons (header slot | 0x100): the object, then 0x400 bytes of each module
    for (int slot = 0; SM4SH_WEAPON_STRIDE && slot < weapon_capacity(); slot++) {
        uint32_t wp = weapon_at(slot);
        if (!wp) continue;
        uint32_t hdr[3] = { (uint32_t)tick, (uint32_t)slot | 0x100, wp };
        fwrite(hdr, 4, 3, s_raw);
        fwrite(G(wp), 1, SM4SH_WEAPON_STRIDE, s_raw);
        for (uint32_t off = 8; off < 0xC4; off += 4) {
            uint32_t m = r32(wp + WP_ACCESSOR + off);
            static const uint8_t zero[0x400];
            fwrite(is_mem2(m) ? G(m) : zero, 1, 0x400, s_raw);
        }
        // the attack module's first 0x2000 bytes (its hitbox slots)
        static const uint8_t zero2[0x2000];
        uint32_t am = wmodule(wp, ACC_ATTACK);
        fwrite(is_mem2(am) ? G(am) : zero2, 1, 0x2000, s_raw);
    }
    fflush(s_raw);
}

// rawx=: per fighter and tick, each module's bytes 0x400..0x1000 (the part raw= leaves out), in the same module order
// (accessor +8 .. +0xC0). Research only (it is where the status frame and the hit records were looked for).
static void dump_rawx(long tick, uint32_t base)
{
    static const uint8_t zero[0xC00];
    for (int slot = 0; slot < SM4SH_FIGHTER_SLOTS; slot++) {
        uint32_t f = fighter_at(base, slot);
        if (!f) continue;
        uint32_t hdr[3] = { (uint32_t)tick, (uint32_t)slot, 0 };
        fwrite(hdr, 4, 3, s_rawx);
        for (uint32_t off = 8; off < 0xC4; off += 4) {
            uint32_t m = r32(f + FT_ACCESSOR + off);
            fwrite(is_mem2(m) && is_mem2(m + 0xC00) ? G(m + 0x400) : zero, 1, 0xC00, s_rawx);
        }
    }
    fflush(s_rawx);
}

// scanvt=<vtable word>@<tick> (research): at that tick every guest word equal to it (an object of that class) and the
// words that point at those objects, written to stderr. How the status-frame record's owner was found.
static uint32_t s_scan_vt;
static long s_scan_tick = -1;
static void scan_objects(void)
{
    enum { MAXO = 512 };
    static uint32_t objs[MAXO];
    int n = 0;
    for (uint32_t a = 0x10000000u; a < 0x4FFFFFF0u && n < MAXO; a += 4)
        if (r32(a) == s_scan_vt) objs[n++] = a;
    fprintf(stderr, "[scan] %d objects with word %08x\n", n, s_scan_vt);
    for (int i = 0; i < n; i++) fprintf(stderr, "[scan] obj %08x\n", objs[i]);
    for (uint32_t a = 0x10000000u; a < 0x4FFFFFF0u; a += 4) {
        uint32_t v = r32(a);
        for (int i = 0; i < n; i++)
            if (v >= objs[i] - 0x40 && v < objs[i] + 0x80) fprintf(stderr, "[scan] ref %08x -> %08x (obj %08x %+d)\n", a, v, objs[i], (int)(v - objs[i]));
    }
    // pointer walk from fighter 0: breadth first through every word that looks like a heap pointer (0x400 bytes per node,
    // the fighter itself in full), up to a depth, printing the chain to the first node that reaches an object
    enum { MAXQ = 400000, HB = 22 };
    static struct { uint32_t addr; int parent; uint32_t off; int depth; } q[MAXQ];
    static uint32_t seen[1u << HB];
    memset(seen, 0, sizeof seen);
    int qn = 0, qi = 0, found = 0;
    q[qn].addr = fighter_at(fighter_base(), 0), q[qn].parent = -1, q[qn].off = 0, q[qn].depth = 0;
    qn++;
    while (qi < qn && found < 12) {
        uint32_t a = q[qi].addr, len = q[qi].depth == 0 ? SM4SH_FIGHTER_STRIDE : 0x400;
        for (uint32_t o = 0; o < len; o += 4) {
            uint32_t v = r32(a + o);
            if (v < 0x10000000u || v >= 0x50000000u || (v & 3)) continue;
            for (int i = 0; i < n; i++)
                if (v >= objs[i] - 0x40 && v < objs[i] + 0x80) {
                    fprintf(stderr, "[walk] HIT obj %08x via %08x+%x (-> %08x); chain:", objs[i], a, o, v);
                    fprintf(stderr, " [%08x+%x]", a, o);
                    for (int k = qi; q[k].parent >= 0; k = q[k].parent) fprintf(stderr, " <- [%08x+%x]", q[q[k].parent].addr, q[k].off);
                    fputc('\n', stderr);
                    found++;
                }
            if (q[qi].depth >= 4 || qn >= MAXQ) continue;
            uint32_t h = (v * 2654435761u) >> (32 - HB);
            while (seen[h] && seen[h] != v) h = (h + 1) & ((1u << HB) - 1);
            if (seen[h] == v) continue;
            seen[h] = v;
            q[qn].addr = v, q[qn].parent = qi, q[qn].off = o, q[qn].depth = q[qi].depth + 1;
            qn++;
        }
        qi++;
    }
    fprintf(stderr, "[walk] visited %d nodes, %d hits\n", qi, found);
}

// cam=1 (research, SM4-CAM): the match camera each tick, "camera": the controller's current eye and interest and fovy (degrees),
// a second pose ("teye", "tat", "tfov": its interest is the current one's, not a target) and the render camera's ("reye", "rat"), read through SM4SH_CAMERA_PTR (ADDRESSES.md "Match camera")
static int s_cam;
static void write_camera(FILE *o)
{
    uint32_t rc = SM4SH_CAMERA_PTR ? r32(SM4SH_CAMERA_PTR) : 0;
    if (!is_mem2(rc) || !is_mem2(rc - CAM_STAGE)) return;
    uint32_t ce = rc - CAM_CUR_EYE, te = rc - CAM_TGT_EYE;
    fputs(",\"camera\":{\"eye\":", o);
    write_v3(o, rf(ce), rf(ce + 4), rf(ce + 8));
    fputs(",\"at\":", o);
    write_v3(o, rf(ce + 0x10), rf(ce + 0x14), rf(ce + 0x18));
    fprintf(o, ",\"fov\":%.9g,\"teye\":", rf(rc - CAM_CUR_FOVY) * 57.29577951);
    write_v3(o, rf(te), rf(te + 4), rf(te + 8));
    fputs(",\"tat\":", o);
    write_v3(o, rf(te + 0x10), rf(te + 0x14), rf(te + 0x18));
    fprintf(o, ",\"tfov\":%.9g,\"reye\":", rf(rc - CAM_TGT_FOVY) * 57.29577951);
    write_v3(o, rf(rc + 0x10), rf(rc + 0x14), rf(rc + 0x18));
    fputs(",\"rat\":", o);
    write_v3(o, rf(rc + 0x1C), rf(rc + 0x20), rf(rc + 0x24));
    fputs(",\"stage\":[", o);
    for (uint32_t k = 0; k < 0x50; k += 4) fprintf(o, "%s%.9g", k ? "," : "", rf(rc - CAM_STAGE + k));
    fputs("]}", o);
}

static void dump_state(long tick, uint32_t base)
{
    if (tick == s_scan_tick) {
        uint32_t pool = r32(SM4SH_OBJPOOL_PTR);
        for (int i = 0; i < 12; i++) {
            uint32_t e = pool + POOL_FIGHTER_BASE + (uint32_t)i * POOL_ENTRY_STRIDE;
            fprintf(stderr, "[pool] entry %d @%08x:", i, e);
            for (int k = 0; k < (int)POOL_ENTRY_STRIDE / 4; k++) fprintf(stderr, " %08x", r32(e + 4 * (uint32_t)k));
            fputc('\n', stderr);
        }
        // S4-30 research: the item pool (entry 4): its id list and the first words of the array it points at
        uint32_t ie = pool + POOL_FIGHTER_BASE + 4 * POOL_ENTRY_STRIDE;
        uint32_t ib = r32(ie), ii = r32(ie + 4);
        fprintf(stderr, "[items] ids @%08x:", ii);
        for (int k = 0; k < 0x40 && is_mem2(ii); k++) fprintf(stderr, " %08x", r32(ii + 4 * (uint32_t)k));
        fputc('\n', stderr);
        for (uint32_t o = 0; o < 0x400 && is_mem2(ib); o += 0x10)
            fprintf(stderr, "[items] base+%03x: %08x %08x %08x %08x\n", o, r32(ib + o), r32(ib + o + 4), r32(ib + o + 8), r32(ib + o + 12));
        {
            uint32_t acc = r32(ib + 0xC);
            fprintf(stderr, "[items] item0 %08x kind %x live %08x acc %08x:", ib, r32(ib + 4), r32(ib + 0x1C), acc);
            for (uint32_t k = 0; k < 0x80 && is_mem2(acc); k += 4) fprintf(stderr, " %08x", r32(acc + k));
            fputc('\n', stderr);
            uint32_t pst = is_mem2(acc) ? r32(acc + ACC_POSTURE) : 0;
            fprintf(stderr, "[items] posture %08x pos %g %g %g lr %g stride %x\n", pst, is_mem2(pst) ? rf(pst + POS_POS) : 0, is_mem2(pst) ? rf(pst + POS_POS + 4) : 0, 0.0, is_mem2(pst) ? rf(pst + POS_LR) : 0, s_it_stride);
        }
        if (s_scan_vt) scan_objects();
    }
    FILE *o = s_out;
    fprintf(o, "{\"tick\":%ld,\"game\":\"sm4sh\"", tick);
    write_rng(o);
    // (The match clock, SM4SH_CLOCK, isn't logged: when it starts relative to the game's frames
    // varies by a frame between runs.)
    fprintf(o, ",\"x\":{\"sm4sh.battle_frame\":%u,\"sm4sh.items_live\":%u", r32(SM4SH_BATTLE_FRAME),
            r32(r32(SM4SH_OBJPOOL_PTR) + POOL_ITEM_COUNTS) >> 16);
    if (POOL_WEAPON_BASE) {   // live objects per pool entry (fighters, weapons, enemies, stage objects, items: ADDRESSES.md "Object pools")
        fputs(",\"sm4sh.pool_live\":[", o);
        for (int i = 0; i < 5; i++)
            fprintf(o, "%s%u", i ? "," : "", r32(r32(SM4SH_OBJPOOL_PTR) + POOL_FIGHTER_BASE + (uint32_t)i * POOL_ENTRY_STRIDE + 0xC) >> 16);
        fputc(']', o);
    }
    fputc('}', o);
    if (s_cam) write_camera(o);
    if (SM4SH_WEAPON_STRIDE) scan_weapons();
    write_events(o, base);
    if (SM4SH_WEAPON_STRIDE) {
        dump_items(o);
        finish_weapons();
    }
    fputs(",\"fighters\":[", o);
    int first = 1;
    for (int slot = 0; slot < SM4SH_FIGHTER_SLOTS; slot++) {
        uint32_t f = fighter_at(base, slot);
        if (f) {
            dump_fighter(o, f, &first);
            // systrace: "@ tick port status anim_frame fighter": the fighter's status at this trace line, so the
            // native-call diff (tools/sm4/smsysdiff) can filter and group by status (the calls of tick T+1 follow it)
            if (s_systrace)
                fprintf(s_systrace, "@ %ld %u %d %g %x\n", tick, r32(f + FT_SLOT),
                        (int)(int32_t)r32(module(f, ACC_STATUS) + ST_KIND), (double)rf(module(f, ACC_MOTION) + MO_FRAME), f);
        }
    }
    fputs("]}\n", o);
    fflush(o);
    if (s_raw) dump_raw(tick, base);
    if (s_rawx) dump_rawx(tick, base);
}

// ---------------------------------------------------------------- hooks

// Direct-route batches (direct=1 with batch=): the match is left the game's own way: from the battle scene's
// update the probe queues a scene change to the title sequence (what the demo start does for the battle, in
// reverse: a string object on the guest stack, the scene manager's change request, the string's destructor,
// each a nested guest call that returns to the top of the update, where the next step runs). The game then
// destroys the battle, makes a fresh title sequence, and its first update starts the next script's match as at
// boot (s_direct_triggered cleared). v304 addresses (ADDRESSES.md, "Leaving a direct-route match").
#define V304_STR_CTOR 0x033FD92Cu     // (string object, char *)
#define V304_STR_DTOR 0x033FD918u     // (string object, 2)
#define V304_SCENE_CHANGE 0x033BA034u // (scene manager, string object): queues a change request
#define V304_NAME_TITLE_SEQ 0x100046ACu // "TitleSequenceScene"
#define V304_SCENE_POP 0x033B9648u    // (scene manager): mode 1 (experiment)
static int s_leave_mode = 0;   // leave=1: the scene manager's "back" request (crashes the update thread today); 0: a change to the title sequence
static uint32_t s_title_seq, s_resume_lr, s_resume_scene, s_resume_sp, s_leave_sp;
static int s_title_wait, s_title_wait_arg = 0, s_title_after_leave;    // title updates to let pass before the next direct start
static int s_leave_step;   // 0: not leaving; 1..: the guest call that is running

static void guest_call(cemu_probe_cpu *cpu, uint32_t fn, uint32_t r3, uint32_t r4)
{
    H->set_gpr(cpu, 3, r3);
    H->set_gpr(cpu, 4, r4);
    H->set_spr(cpu, CEMU_PROBE_SPR_LR, SM4SH_SCENE_UPDATE);
    H->set_spr(cpu, CEMU_PROBE_SPR_PC, fn);
}

// Run at the top of the update after each nested call; returns 1 when it set up the next call.
static int leave_step(cemu_probe_cpu *cpu)
{
    uint32_t str = s_leave_sp + 8;
    switch (s_leave_step++) {
    case 1: guest_call(cpu, V304_SCENE_CHANGE, r32(s_resume_scene), str); return 1;
    case 2: guest_call(cpu, V304_STR_DTOR, str, 2); return 1;
    default:   // done: the battle scene's own update goes on
        s_leave_step = 0;
        H->set_gpr(cpu, 1, s_resume_sp);
        H->set_gpr(cpu, 3, s_resume_scene);
        H->set_spr(cpu, CEMU_PROBE_SPR_LR, s_resume_lr);
        return 0;
    }
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9;
}

// The hold of park= / parksecs= (single-core emulation: every guest thread waits with this one, the GPU and audio for their
// next command). Once per boot.
static void park_hold(void)
{
    s_parked = 1;
    double t0 = now_s();
    struct timespec step = { 0, 20 * 1000 * 1000 };
    if (s_park_dir[0]) {
        char parked[600], go[600];
        snprintf(parked, sizeof parked, "%s/parked", s_park_dir);
        snprintf(go, sizeof go, "%s/park.go", s_park_dir);
        FILE *f = fopen(parked, "w");
        if (f) fputs("1\n", f), fclose(f);
        fprintf(stderr, "[probe] park: waiting at the match's first fighter frame for %s\n", go);
        FILE *g;
        while (!(g = fopen(go, "r"))) nanosleep(&step, NULL);
        fclose(g);
        fprintf(stderr, "[probe] park: go after %.1f s\n", now_s() - t0);
    } else {
        fprintf(stderr, "[probe] park: holding %.1f s at the match's first fighter frame\n", s_park_secs);
        while (now_s() - t0 < s_park_secs) nanosleep(&step, NULL);
        fprintf(stderr, "[probe] park: held %.1f s\n", now_s() - t0);
    }
}

// The match's first fighter frame: the battle scene updating with port 0's fighter made, its frame counter still 0.
static int at_match_start(cemu_probe_cpu *cpu)
{
    if (r32(H->get_gpr(cpu, 3) + SCENE_VTABLE) != SM4SH_VT_BATTLE) return 0;
    if (s_direct && !s_direct_triggered) return 0;
    uint32_t base = fighter_base();
    return base && fighter_at(base, 0) && r32(SM4SH_BATTLE_FRAME) == 0;
}

// ---------------------------------------------------------------- place (the playtest's reposition)
//
// docs/PLAYTEST.md §2 "Place" and §15; research/sm4sh/claims.toml sm4sh.playtest.place-*. Every fighter of the match goes to
// its mark, standing, speeds zero, facing set, as Ultimate's plugin does (probes/switch/plugin/src/place.rs). Two triggers,
// both off unless the run asks for them (a trace without them never changes):
//   - play mode (tools/emu_match.py sm4sh --padrouter): probe arg marks=x,y,facing;x,y,facing;... (data/playtest/marks.toml,
//     per port) and placeseq=<file>, where emu_match's PlaceBridge (the router subscription) writes the number of place
//     commands heard since it subscribed; the probe looks at the file once a battle frame and places when the count grew;
//   - a trace script's `place <tick> <port> <x> <y> <facing>` lines: that fighter before tick <tick>'s update (record <tick>
//     shows it placed), for tests.
// What the place writes, before the fighter's update of the frame (the scene update's start): the position and the previous
// position (so the ground module's sweep starts at the mark), the facing and the model yaw, every kinetic energy's speed
// zero, the hitstun frames zero, and the status module's own request for Wait (+0x54, what the MSC's change-status request,
// sys 0x18 selector 3, writes: the game makes the change in this frame's status step, with the old status's exit code and
// Wait's own setup, which takes the situation to the ground). A fighter in hitlag is placed the frame after its hitlag ends;
// one dead, reviving, in its entrance or not yet made is left alone. placelog=1 logs every fighter for 40 frames after a place.

// The place's log lines; in play mode with the input watch's prefix, so emu_match relays them to the session's emu_match.out.
static void place_note(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs(s_play ? "sm4sh probe: play: " : "sm4sh probe: ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static void parse_marks(const char *s)
{
    memset(s_marks, 0, sizeof s_marks);
    for (int p = 0; s && *s && p < MAX_PORTS; p++) {
        float x, y, f;
        if (sscanf(s, "%f,%f,%f", &x, &y, &f) == 3) s_marks[p] = (place_mark){ x, y, f < 0 ? -1.0f : 1.0f, 1 };
        s = strchr(s, ';');
        if (s) s++;
    }
}

static unsigned read_place_seq(void)
{
    FILE *f = fopen(s_place_seq, "r");
    unsigned v = 0;
    if (f) {
        if (fscanf(f, "%u", &v) != 1) v = s_place_seen;   // (a half-written file: the bridge renames into place, so rare)
        fclose(f);
    }
    return v;
}

static int place_left_alone(int32_t st)
{
    return st == SM4SH_ST_DEAD || st == SM4SH_ST_REBIRTH || st == SM4SH_ST_STANDBY || st == (int32_t)SM4SH_STATUS_ENTRY ||
           st == SM4SH_STATUS_CREATED;
}

static uint32_t place_hitlag(uint32_t f)
{
    uint32_t sp = module(f, ACC_STOP);
    uint32_t a = r32(sp + SP_HITLAG), b = r32(sp + SP_HITLAG_ATTACK);
    if (a > 0x1000) a = 0;   // (not a frame count: the module isn't the layout's)
    if (b > 0x1000) b = 0;
    return a > b ? a : b;
}

// The statuses an airborne fighter's own status code (a jump's, a fall's, a launch's) moves it to on touching the floor it was
// put on (Landing, LandingLight, the aerial's and the special fall's landings, DownBound, the techs): the place's request is
// overwritten by that change in its frame, so it is asked again the frame after.
static int place_landed(int32_t st)
{
    return (st >= 0x16 && st <= 0x19) || st == 0x4D || st == 0x64 || st == 0x65;
}

static void place_fighter(uint32_t f, int port, place_mark m, long when, int again)
{
    uint32_t pos = module(f, ACC_POSTURE), st = module(f, ACC_STATUS), ki = module(f, ACC_KINETIC), gr = module(f, ACC_GROUND);
    int32_t was = (int32_t)r32(st + ST_KIND);
    uint32_t sit = r32(st + ST_SITUATION);
    float wx = rf(pos + POS_POS), wy = rf(pos + POS_POS + 4);
    if (again && place_landed(was)) m.y = wy;   // (landed out of the air: on the floor under the mark, kept)
    wf(pos + POS_POS, m.x), wf(pos + POS_POS + 4, m.y);
    wf(pos + POS_PREV_POS, m.x), wf(pos + POS_PREV_POS + 4, m.y);
    // the ground module's collision shape (ground +0x18): its box, its position, the sweep's start and its last good position,
    // all moved to the mark (else the ground step sweeps from the old place to the mark and stops at the first wall or floor
    // underside in between, or a ledge hang holds the fighter where it was), and the module's body centre (+0x80) with them
    uint32_t sh = is_mem2(gr) ? r32(gr + GR_SHAPE) : 0;
    if (is_mem2(sh)) {
        float dx = m.x - rf(sh + GS_POS), dy = m.y - rf(sh + GS_POS + 4);
        for (int i = 0; i < 4; i += 2) wf(sh + GS_BOX + 4 * i, rf(sh + GS_BOX + 4 * i) + dx), wf(sh + GS_BOX + 4 * i + 4, rf(sh + GS_BOX + 4 * i + 4) + dy);
        for (uint32_t o = GS_POS; o <= GS_POS + 0x10; o += 8) wf(sh + o, m.x), wf(sh + o + 4, m.y);
        wf(gr + GR_CENTRE, rf(gr + GR_CENTRE) + dx), wf(gr + GR_CENTRE + 4, rf(gr + GR_CENTRE + 4) + dy);
    }
    // a grounded fighter keeps the floor line it stands on (its y is the line's): put at another height (a platform's, the
    // main floor's from a platform, a mark above the floor) it is made airborne, as a jump leaves the ground, and finds the
    // floor under the mark itself (Fall, then its landing, which the place turns into Wait: place_frame)
    int lifted = 0;
    if (is_mem2(gr) && sit == 0 && (m.y - wy > 0.01f || wy - m.y > 0.01f)) {
        w32(gr + GR_AIR, 4), w32(gr + GR_AIR + 4, 5);
        w32(st + ST_SITUATION, 2), w32(st + ST_SITUATION + 4, 2), w32(st + ST_AIR, 4);
        lifted = 1;
    }
    wf(pos + POS_LR, m.f), wf(pos + POS_ROT_Y, 90.0f * m.f);
    for (int e = 0; e < KI_ENERGY_COUNT; e++) {
        uint32_t en = r32(ki + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * e);
        if (is_mem2(en)) wf(en + EN_SPEED, 0.0f), wf(en + EN_SPEED + 4, 0.0f);
    }
    // the motion energy's carried speed (+0x60: what the next status's setup turns into its own speed, so Wait slid on out of
    // a forward smash's root motion)
    uint32_t en0 = r32(ki + KI_ENERGY_PTRS);
    if (is_mem2(en0)) wf(en0 + EN_MOTION_CARRY, 0.0f), wf(en0 + EN_MOTION_CARRY + 4, 0.0f);
    w32(f + FT_HITSTUN, 0);
    w32(st + ST_REQUEST, SM4SH_ST_WAIT);
    *G(st + ST_REQUEST_CLEAR) = 0;
    // out of the air, a ledge hang or lifted: watched for a few frames and placed once more when it lands or stands off its mark
    s_place_again[port] = !again && (sit != 0 || lifted) ? PLACE_AGAIN_FRAMES : 0;
    s_place_again_at[port] = m;
    place_note("place: tick %ld: P%d placed%s at (%g, %g) facing %g; was status %#x situation %u at (%.3f, %.3f)%s\n", when, port + 1,
               again ? " again" : "", (double)m.x, (double)m.y, (double)m.f, (unsigned)was, sit, (double)wx, (double)wy,
               lifted ? ", lifted off its floor" : "");
}

static void place_log_line(uint32_t f, int port, long when)
{
    uint32_t pos = module(f, ACC_POSTURE), st = module(f, ACC_STATUS), ki = module(f, ACC_KINETIC);
    float vx = 0, vy = 0;
    for (int e = 0; e < KI_ENERGY_COUNT; e++) {
        uint32_t en = r32(ki + KI_ENERGY_PTRS + KI_ENERGY_STRIDE * e);
        if (is_mem2(en)) vx += rf(en + EN_SPEED), vy += rf(en + EN_SPEED + 4);
    }
    place_note("placelog tick %ld: P%d status %d pos %.4f %.4f facing %g situation %u vel %.4f %.4f hitlag %u\n", when,
            port + 1, (int32_t)r32(st + ST_KIND), (double)rf(pos + POS_POS), (double)rf(pos + POS_POS + 4), (double)rf(pos + POS_LR),
            r32(st + ST_SITUATION), (double)vx, (double)vy, place_hitlag(f));
}

// At a battle scene update's start, before this frame's fighter updates. `tick`: the trace's tick being computed (the
// script's lines), or -1 in play mode (the router's count).
static void place_frame(long tick)
{
    if (!ST_REQUEST) return;   // (v304 only)
    uint32_t base = fighter_base();
    if (!base || !fighter_at(base, 0)) return;
    long now = tick;
    if (tick < 0) {
        if (!s_place_seq[0]) return;
        now = ++s_place_frame;
        unsigned seq = read_place_seq();
        if (seq != s_place_seen) {
            place_note("place: tick %ld: place command (router count %u, %u new)\n", now, seq, seq - s_place_seen);
            s_place_seen = seq;
            memcpy(s_place_want, s_marks, sizeof s_marks);
            s_place_since = now;
            if (s_placelog) s_placelog_until = now + PLACE_LOG_FRAMES;
        }
    } else {
        while (s_next_place < s_nplace && s_place_lines[s_next_place].tick <= tick) {
            int p = s_place_lines[s_next_place].port;
            if (s_place_lines[s_next_place].tick == tick)
                s_place_want[p] = (place_mark){ s_place_lines[s_next_place].x, s_place_lines[s_next_place].y, s_place_lines[s_next_place].f, 1 };
            s_place_since = tick;
            if (s_placelog) s_placelog_until = tick + PLACE_LOG_FRAMES;
            place_note("place: tick %ld: place (script) P%d\n", tick, p + 1);
            s_next_place++;
        }
    }
    for (int p = 0; p < MAX_PORTS; p++) {
        uint32_t f = fighter_at(base, p);
        if (!f) { s_place_want[p].on = 0; continue; }
        if (s_place_again[p] && !s_place_want[p].on) {
            uint32_t st = module(f, ACC_STATUS), pos = module(f, ACC_POSTURE);
            int32_t k = (int32_t)r32(st + ST_KIND);
            int grounded = r32(st + ST_SITUATION) == 0;
            float dx = rf(pos + POS_POS) - s_place_again_at[p].x;
            if (k == SM4SH_ST_WAIT && grounded && dx < 1e-3f && dx > -1e-3f) {
                s_place_again[p] = 0;   // standing at its mark
            } else if ((k == SM4SH_ST_WAIT && grounded) || place_landed(k)) {
                place_note("place: tick %ld: P%d is in status %#x after the place: placed again\n", now, p + 1, (unsigned)k);
                place_fighter(f, p, s_place_again_at[p], now, 1);
                s_place_again[p] = 0;
            } else if (grounded || --s_place_again[p] <= 0) {
                s_place_again[p] = 0;   // (something else: the fighter's own input moved it on, or it never landed)
            }
        }
        if (s_place_want[p].on) {
            int32_t st = (int32_t)r32(module(f, ACC_STATUS) + ST_KIND);
            int waiting = now - s_place_since < PLACE_HITLAG_WAIT;
            if (place_left_alone(st)) {
                s_place_want[p].on = 0;
                place_note("place: tick %ld: P%d left alone (status %#x)\n", now, p + 1, (unsigned)st);
            } else if (waiting && place_hitlag(f)) {
                // placed once its hitlag has ended: at the first frame start that reads 0 (the frame before gave a flinch
                // its knockback speed, which the place clears)
            } else {
                s_place_want[p].on = 0;
                s_place_again[p] = 0;
                place_fighter(f, p, s_place_want[p], now, 0);
            }
        }
        if (now <= s_placelog_until) place_log_line(f, p, now);
    }
}

static int on_tick(cemu_probe_cpu *cpu)
{
    if (r32(H->get_gpr(cpu, 3) + SCENE_VTABLE) != SM4SH_VT_BATTLE) return 0;
    if (!sm4sh_menu_in_battle()) return 0;   // between batch tests: the old match is being quit
    if (s_direct && !s_direct_triggered) return 0;
    if (s_leave_step) return 0;
    uint32_t base = fighter_base();
    if (!base || !fighter_at(base, 0)) return 0;
    if (s_tick < 0 && s_seed_mode) seed_rng();
    // Ticks are numbered by the battle scene's own frame counter (tick = frame + 3). The fighters
    // exist a few frames before that counter starts, but how many depends on host timing (disc
    // loading), so those frames are not traced: the trace starts at tick 4, the first counted
    // frame, and the game state at every tick is the same in every run.
    uint32_t bf = r32(SM4SH_BATTLE_FRAME);
    if ((s_rulesdump || getenv("SM4SH_DUMP_SETTINGS")) && bf == 1) {
        fprintf(stderr, "[probe] settings 10470d00:");
        for (int i = 0; i < 0x100; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", G(0x10470D00u)[i]);
        fputc('\n', stderr);
    }
    if (bf == 0) {
        rng_read(s_rng_prev);   // draws before the first traced tick aren't logged
        s_rng_valid = 1;
        s_tick = 3;
        return 0;
    }
    s_tick = (long)bf + 3;
    if (s_wavticks) { fprintf(s_wavticks, "%ld %llu\n", s_tick, (unsigned long long)s_audio_frames); fflush(s_wavticks); }
    if (s_memdump[0]) memdump(s_tick);
    if (s_mempoke[0]) mempoke(s_tick);
    dump_state(s_tick, base);
    fx_scan(s_tick);
    if (s_fxlog || s_sndlog || s_fxlog_auto) { sndmod_flush(); sndmod_install(); }
    if (s_shot_trigger[0] && !s_shot_made && s_tick >= s_shot_tick) {
        FILE *t = fopen(s_shot_trigger, "w");
        if (t) fclose(t);
        s_shot_made = 1;
        fprintf(stderr, "[probe] tick %ld: created %s\n", s_tick, s_shot_trigger);
        char tp[600];
        snprintf(tp, sizeof tp, "%s.ticks", s_shot_trigger);
        if (s_shot_times) fclose(s_shot_times);
        s_shot_times = fopen(tp, "w");
    }
    if (s_shot_times && s_shot_made) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        fprintf(s_shot_times, "%ld %lld.%09ld\n", s_tick, (long long)ts.tv_sec, ts.tv_nsec);
        fflush(s_shot_times);
    }
    if (s_max_ticks && s_tick + 1 >= s_max_ticks) {
        if (s_direct && s_batch_i >= 0 && s_batch_i + 1 < s_nbatch) {
            fprintf(stderr, "[probe] %ld ticks traced\n", s_tick + 1);
            if (load_test(s_batch_i + 1)) H->quit(2);
            fprintf(stderr, "[probe] direct batch: leaving the match for the next\n");
            s_resume_lr = H->get_spr(cpu, CEMU_PROBE_SPR_LR);
            s_resume_scene = H->get_gpr(cpu, 3);
            s_resume_sp = H->get_gpr(cpu, 1);
            s_leave_sp = s_resume_sp - 0x80;
            w32(s_leave_sp, s_resume_sp);   // back chain of the scratch frame (the string object lives at +8..+0x50)
            memset(G(s_leave_sp + 4), 0, 0x4C);
            s_direct_triggered = 0;
            s_title_wait = s_title_wait_arg;
            s_title_after_leave = s_leave_mode != 1 || s_title_wait_arg > 0;
            if (s_leave_mode == 1) {   // pop: ask the scene manager to go back to the scene below
                s_leave_step = 3;
                s_title_after_leave = s_title_wait_arg > 0;
                guest_call(cpu, V304_SCENE_POP, r32(s_resume_scene), 0);
                return 1;
            }
            s_leave_step = 1;
            H->set_gpr(cpu, 1, s_leave_sp);
            guest_call(cpu, V304_STR_CTOR, s_leave_sp + 8, V304_NAME_TITLE_SEQ);
            return 1;
        }
        if (s_batch_i >= 0 && s_batch_i + 1 < s_nbatch) {
            // Next test in this boot: quit the match through the pause menu and let the menu
            // driver bring up the next one (the tracer waits: sm4sh_menu_in_battle).
            fprintf(stderr, "[probe] %ld ticks traced\n", s_tick + 1);
            if (load_test(s_batch_i + 1)) H->quit(2);
            sm4sh_menu_end_match();
            return 0;
        }
        fprintf(stderr, "[probe] %ld ticks traced, quitting\n", s_tick + 1);
        H->quit(0);
    }
    s_tick++;
    advance_script(s_tick);
    if (s_nplace) place_frame(s_tick);
    // A fighter is in play once it has left its entrance (or at GO, whichever comes first).
    for (int p = 0; p < MAX_PORTS; p++) {
        uint32_t f = fighter_at(base, p);
        if (!f || s_in_play[p]) continue;
        int32_t st = (int32_t)r32(module(f, ACC_STATUS) + ST_KIND);
        if (st == (int32_t)SM4SH_STATUS_ENTRY) s_seen_entry[p] = 1;
        else if (s_seen_entry[p] && st != SM4SH_STATUS_CREATED) s_in_play[p] = 1;
        if (r32(SM4SH_CLOCK)) s_in_play[p] = 1;
        s_in_play_tick[p] = s_tick;
    }
    // "percent" lines due now: the fighter's damage before this tick runs (slot = port). The game
    // zeroes damage while it sets the fighter up for the entrance, so a match-start line (tick 0)
    // waits until the fighter is past its creation and entrance statuses, i.e. first in play.
    while (s_next_percent < s_npercent && s_percent[s_next_percent].tick <= s_tick) {
        int p = s_percent[s_next_percent].port;
        uint32_t f = fighter_at(base, p);
        if (f && s_percent[s_next_percent].tick == 0) {
            if (!s_in_play[p]) break;   // not yet: retry next tick
        } else if (s_percent[s_next_percent].tick != s_tick) {
            f = 0;
        }
        float v = s_percent[s_next_percent++].value;
        int meter = s_percent[s_next_percent - 1].meter;
        if (!f || (meter && !FT_WORK_FLOAT_INSTANCE)) { fprintf(stderr, "[probe] percent for port %d not applied (no fighter or tick missed)\n", p); continue; }
        if (meter) {
            wf(f + FT_WORK_FLOAT_INSTANCE + 4 * 0x2F, v);
            fprintf(stderr, "[probe] tick %ld: port %d meter := %g\n", s_tick, p, v);
            continue;
        }
        wf(f + FT_PERCENT, v);
        s_prev[p].percent = v;   // not a hit
        fprintf(stderr, "[probe] tick %ld: port %d percent := %g\n", s_tick, p, v);
    }
    return 0;
}

// systrace=: one line per MSC native call while ticks are traced: "tick ctx code pc sys: args -> result"
// (ctx = the interpreter's owner argument, code = the running file's code base, pc = the sys
// instruction's offset in it, all hex). A research aid: which natives the status scripts call, with what.
static void on_msc_sys(uint32_t addr, cemu_probe_cpu *cpu)
{
    if (s_tick < 0) return;
    if (addr == SM4SH_MSC_SYS_CALL) {
        uint32_t r1 = H->get_gpr(cpu, 1), argc = H->get_gpr(cpu, 10), sys = H->get_gpr(cpu, 6);
        uint32_t argv = r32(H->get_gpr(cpu, 4)), code = r32(r1 + 0x10), pc = H->get_gpr(cpu, 30);
        fprintf(s_systrace, "%ld %x %x %x %x:", s_tick, H->get_gpr(cpu, 3), code, pc, sys);
        for (uint32_t i = 0; i < argc && i < 16; i++) fprintf(s_systrace, " %x", r32(argv + 4 * i));
    } else {
        fprintf(s_systrace, " -> %x\n", H->get_gpr(cpu, 3));
    }
}

// fxlog=: the effect requests and the effect manager's slots while ticks are traced, one JSON line each (the FX sweep,
// tools/sm4/s4fxsweep.py; ADDRESSES.md "Effects"). Requests come from the effect module's entries (every caller: the
// ACMD effect commands, directly or through the module's command entry, the MSC, the game's code), logged with the tick being
// computed; a slot's start / end are found by comparing the manager's slots at the start of each tick with the last tick's,
// logged with the tick whose update made the change:
//   {"t":T,"ev":"req","fn":"req|follow|global|continual","own":OWNER,"id":"XXXXXXXX","joint":J,"pos":[..],"rot":[..],
//    "rpos":[..],"rrot":[..],"size":S,"flag":F}   (follow: no rpos / rrot; flag = r9; global / continual: raw words)
//   {"t":T,"ev":"kill_kind|detach_kind|off","own":OWNER,"a":[r4,r5,r6]}
//   {"t":T,"ev":"start|end","slot":N,"id":"XXXXXXXX","owner":"XXXXXXXX","who":OWNER}
// OWNER: {"f":port} a fighter, {"w":slot,"kind":K,"port":P,"item":ID} a weapon (ID: the trace's item id once it has one),
// {} anything else (the stage, the system). A request's and a kill's OWNER also carries "lr" / "lr2": the caller's return
// address and its caller's (ACMD handlers lie in 0x02BD0000..0x02BF0000, the module's command entry in 0x02C2CEC8..0x02C31500).

// The object an effect module belongs to, as an OWNER object (above).
static void fx_owner_of_acc(uint32_t acc, char *buf, size_t n)
{
    uint32_t base = fighter_base();
    for (int s = 0; base && s < SM4SH_FIGHTER_SLOTS; s++)
        if (acc == base + (uint32_t)s * SM4SH_FIGHTER_STRIDE + FT_ACCESSOR) { snprintf(buf, n, "{\"f\":%d}", s); return; }
    uint32_t cap = weapon_capacity();
    for (uint32_t s = 0; s < cap && s < MAX_WEAPONS; s++) {
        uint32_t w = weapon_at((int)s);
        if (!w || acc != w + WP_ACCESSOR) continue;
        if (s_wp[s].live && s_wp[s].kind == r32(w + WP_KIND))
            snprintf(buf, n, "{\"w\":%u,\"kind\":%u,\"port\":%d,\"item\":%u}", s, r32(w + WP_KIND), weapon_owner(w), s_wp[s].id);
        else
            snprintf(buf, n, "{\"w\":%u,\"kind\":%u,\"port\":%d}", s, r32(w + WP_KIND), weapon_owner(w));
        return;
    }
    snprintf(buf, n, "{}");
}

// The object whose effect module carries this manager owner word (the low 14 bits name the module).
static void fx_owner_of_word(uint32_t word, char *buf, size_t n)
{
    uint32_t base = fighter_base();
    for (int s = 0; base && s < SM4SH_FIGHTER_SLOTS; s++) {
        uint32_t f = base + (uint32_t)s * SM4SH_FIGHTER_STRIDE;
        if (!fighter_at(base, s)) continue;
        uint32_t m = r32(f + FT_ACCESSOR + ACC_EFFECT);
        if (is_mem2(m) && ((r32(m + 0x10) ^ word) & 0x3FFF) == 0) { snprintf(buf, n, "{\"f\":%d}", s); return; }
    }
    uint32_t cap = weapon_capacity();
    for (uint32_t s = 0; s < cap && s < MAX_WEAPONS; s++) {
        uint32_t w = weapon_at((int)s);
        if (!w) continue;
        uint32_t m = r32(w + WP_ACCESSOR + ACC_EFFECT);
        if (is_mem2(m) && ((r32(m + 0x10) ^ word) & 0x3FFF) == 0) { fx_owner_of_acc(w + WP_ACCESSOR, buf, n); return; }
    }
    snprintf(buf, n, "{}");
}

static void fx_vec(FILE *o, const char *key, uint32_t p)
{
    if (p < 0x00800000u || p >= 0x50000000u) { fprintf(o, ",\"%s\":null", key); return; }   // (the arguments live on the guest stack, below MEM2)
    fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, rf(p), rf(p + 4), rf(p + 8));
}

static void on_fx_hook(uint32_t addr, cemu_probe_cpu *cpu)
{
    if (s_tick < 0 || !s_fxlog) return;
    uint32_t mod = H->get_gpr(cpu, 3), r[11];
    for (int i = 4; i <= 10; i++) r[i] = H->get_gpr(cpu, i);
    char own[160];
    fx_owner_of_acc(is_mem2(mod) ? r32(mod + 4) : 0, own, sizeof own);
    // who asked: the return address into the caller and the caller's own (the back chain; at a function's first instruction r1 is
    // still the caller's frame): an ACMD command's handler, the module's command entry, the MSC's natives, the game's code
    uint32_t sp = H->get_gpr(cpu, 1), lr = H->get_spr(cpu, CEMU_PROBE_SPR_LR), lr2 = 0;
    if (sp >= 0x00800000u && sp < 0x50000000u) {
        uint32_t up = r32(sp);
        if (up >= 0x00800000u && up < 0x50000000u) lr2 = r32(up + 4);
    }
    size_t ol = strlen(own);
    if (ol > 1) snprintf(own + ol - 1, sizeof own - ol + 1, "%s\"lr\":\"%08X\",\"lr2\":\"%08X\"}", ol > 2 ? "," : "", lr, lr2);
    FILE *o = s_fxlog;
    if (addr == SM4SH_FX_REQ || addr == SM4SH_FX_FOLLOW) {
        int follow = addr == SM4SH_FX_FOLLOW;
        fprintf(o, "{\"t\":%ld,\"ev\":\"req\",\"fn\":\"%s\",\"own\":%s,\"id\":\"%08X\",\"joint\":%d", s_tick, follow ? "follow" : "req", own, r[4],
                (int32_t)r[5]);
        fx_vec(o, "pos", r[6]);
        fx_vec(o, "rot", r[7]);
        if (!follow) fx_vec(o, "rpos", r[8]), fx_vec(o, "rrot", r[9]);
        fprintf(o, ",\"size\":%.9g,\"flag\":%u}\n", H->get_fpr(cpu, 1), follow ? r[9] : r[10]);
    } else if (addr == SM4SH_FX_GLOBAL || addr == SM4SH_FX_CONTINUAL) {
        // global (the hit sets, the victim the owner): pos* r5, rot* r6, size f1; continual: raw
        fprintf(o, "{\"t\":%ld,\"ev\":\"req\",\"fn\":\"%s\",\"own\":%s,\"id\":\"%08X\"", s_tick, addr == SM4SH_FX_GLOBAL ? "global" : "continual", own, r[4]);
        if (addr == SM4SH_FX_GLOBAL) fx_vec(o, "pos", r[5]), fx_vec(o, "rot", r[6]);
        fprintf(o, ",\"a\":[%u,%u,%u,%u,%u,%u],\"size\":%.9g}\n", r[5], r[6], r[7], r[8], r[9], r[10], H->get_fpr(cpu, 1));
    } else {
        const char *ev = addr == SM4SH_FX_KILL_KIND ? "kill_kind" : addr == SM4SH_FX_DETACH_KIND ? "detach_kind" : "off";
        fprintf(o, "{\"t\":%ld,\"ev\":\"%s\",\"own\":%s,\"a\":[%u,%u,%u]}\n", s_tick, ev, own, r[4], r[5], r[6]);
    }
}

// Once a tick (before this tick's update): the manager's slots that started or ended in the update of `tick`.
static void fx_scan(long tick)
{
    if (!s_fxlog || !SM4SH_FX_MGR_PTR) return;
    uint32_t mgr = r32(SM4SH_FX_MGR_PTR);
    if (!is_mem2(mgr)) return;
    for (int i = 0; i < SM4SH_FX_SLOTS; i++) {
        uint32_t e = mgr + FXM_SLOT0 + (uint32_t)i * FXM_STRIDE;
        uint32_t live = r32(e) != 0, id = r32(e + 4), owner = r32(e + 8);
        int was = s_fxm[i].live != 0;
        int changed = was && live && (s_fxm[i].id != id || s_fxm[i].owner != owner);
        char who[96];
        if (was && (!live || changed)) {   // (the owner may be gone already: named by the word only)
            fprintf(s_fxlog, "{\"t\":%ld,\"ev\":\"end\",\"slot\":%d,\"id\":\"%08X\",\"owner\":\"%08X\"}\n", tick, i, s_fxm[i].id, s_fxm[i].owner);
        }
        if (live && (!was || changed)) {
            fx_owner_of_word(owner, who, sizeof who);
            fprintf(s_fxlog, "{\"t\":%ld,\"ev\":\"start\",\"slot\":%d,\"id\":\"%08X\",\"owner\":\"%08X\",\"who\":%s}\n", tick, i, id, owner, who);
        }
        s_fxm[i].live = live, s_fxm[i].id = id, s_fxm[i].owner = owner;
    }
}

// The ACMD sound commands' handlers (fxlog=, v304): each command's index is looked up in the ACMD command table (sorted (hash,
// index) pairs) and its handler read from the handler table by index (ADDRESSES.md "Effects"); a hook on each handler logs
//   {"t":T,"ev":"snd","cmd":"NAME","r3":..,"r4":..,"w":[..]}   (r4's first words: the command's own words)
static const struct { uint32_t hash; const char *name; } k_snd_cmds[] = {
    {0xE5751F0Au, "Sound_Effect"}, {0xCDBF3106u, "Sound_Effect2"}, {0xE022FE8Au, "Sound_Effect3"}, {0xF7016A91u, "Sound_Effect4"},
    {0xF920748Au, "Stop_Sound_Effect"}, {0xFB98EE28u, "Transient_SE"}, {0x3A775D26u, "Play_SE_No_3D"}, {0x3D2CFA86u, "Low_Voice_Clip"},
    {0x7F0F890Eu, "PLAY_FLY_VOICE"}, {0xB73EF69Cu, "PLAY_SE_REMAIN"}, {0xF4B1C95Bu, "STOP_SE_STATUS"}, {0x602DD264u, "STOP_SE_ALL"},
    {0x5FC8FA49u, "unk_5FC8FA49"}, {0x01A5A27Cu, "unk_01A5A27C"}, {0x3A1C50C4u, "PLAY_DAMAGESTOP"}, {0x40639C05u, "PLAY_SEQUENCE_DAMAGESTOP"},
};
#define N_SND_CMDS (sizeof k_snd_cmds / sizeof k_snd_cmds[0])
static uint32_t s_snd_handler[N_SND_CMDS];

static void snd_hooks_install(void)
{
    if (!SM4SH_ACMD_CMD_TABLE) return;
    for (size_t k = 0; k < N_SND_CMDS; k++) {
        for (uint32_t i = 0; i < SM4SH_ACMD_NCMDS; i++) {
            uint32_t e = SM4SH_ACMD_CMD_TABLE + 8 * i;
            if (r32(e) != k_snd_cmds[k].hash) continue;
            uint32_t idx = r32(e + 4), h = idx < SM4SH_ACMD_NCMDS ? r32(SM4SH_ACMD_HANDLERS + 4 * idx) : 0;
            if (h >= 0x02000000u && h < 0x10000000u) {
                s_snd_handler[k] = h;
                H->add_hook(h);
            }
            fprintf(stderr, "[probe] sound command %s: index %u, handler %08x\n", k_snd_cmds[k].name, idx, h);
            break;
        }
    }
}

static int on_snd_hook(uint32_t addr, cemu_probe_cpu *cpu)
{
    size_t k = 0;
    while (k < N_SND_CMDS && s_snd_handler[k] != addr) k++;
    if (k == N_SND_CMDS) return 0;
    FILE *o = snd_out();
    if (s_tick < 0 || !o) return 1;
    // r5 the script's runner: +0 the script, +4 the command being run (its index, then its parameter words); r3 the owner's
    // object: +0 the port in the high half (Fox the dummy 0x00010000), +4 a kind word (fighters 0x2C); +0x18 the motion frame
    uint32_t r3 = H->get_gpr(cpu, 3), r5 = H->get_gpr(cpu, 5), pc = is_mem2(r5) ? r32(r5 + 4) : 0;
    char own[160];
    fx_owner_of_acc(r3, own, sizeof own);
    fprintf(o, "{\"t\":%ld,\"ev\":\"snd\",\"cmd\":\"%s\",\"own\":%s,\"o\":[\"%08X\",\"%08X\",\"%08X\"],\"frame\":%.6g,\"a\":[", s_tick,
            k_snd_cmds[k].name, own, r3, is_mem2(r3) ? r32(r3) : 0, is_mem2(r3) ? r32(r3 + 4) : 0, is_mem2(r5) ? rf(r5 + 0x18) : 0.0);
    for (int j = 1; j <= 4; j++) fprintf(o, "%s\"%08X\"", j > 1 ? "," : "", is_mem2(pc) ? r32(pc + 4 * (uint32_t)j) : 0);
    fputs("]}\n", o);
    return 1;
}

// The sound module's own calls (sndlog= / fxlog=, v304): the module (accessor +0xA4, ACC_SOUND) of fighter 0 gives the
// vtable at the first traced tick; its play / stop entries are hooked (sndvt=1 hooks every entry instead, the census that
// found them). Every object's sound module is of this class, so a hook sees the scripts', the MSC's and the game code's own
// calls alike. Each call is logged at its return (a hook on the caller's next instruction), with the result: the handle.
//   {"t":T,"ev":"sndmod","fn":NAME,"off":"0x54","own":OWNER,"id":"XXXXXXXX","a":[r5..r9],"f1":F,"ret":"XXXXXXXX","lr":..,"lr2":..}
static const struct { uint32_t off; const char *name; } k_sndmod[] = {
    {0x54, "play_se"}, {0x5C, "play_se_no3d"}, {0x6C, "play_transient"}, {0x7C, "play_voice"}, {0xB4, "play_se2"},
    {0xD4, "play_fly_voice"}, {0x11C, "stop_se"}, {0x18C, "stop_status_se"},
};
#define N_SNDMOD (sizeof k_sndmod / sizeof k_sndmod[0])
#define SNDVT_MAX 160
static int s_sndvt;                       // sndvt=1: census, every vtable entry
static uint32_t s_sndmod_vt;              // fighter 0's module's vtable (0 until found)
static uint32_t s_sndmod_vts[8];          // every sound-module vtable seen (fighters', weapons')
static int s_nsndmod_vts;
static struct { uint32_t fn, off; } s_sndmod_fn[512];   // hooked functions and their vtable offset
static int s_nsndmod_fn;
static uint32_t s_sndmod_ret[64];         // return sites hooked
static int s_nsndmod_ret;
static struct { uint32_t ret, sp; char row[768]; } s_sndmod_pend[16];
static int s_nsndmod_pend;

static void sndmod_owner(uint32_t mod, char *buf, size_t n)
{
    uint32_t base = fighter_base();
    for (int s = 0; base && s < SM4SH_FIGHTER_SLOTS; s++)
        if (fighter_at(base, s) && module(base + (uint32_t)s * SM4SH_FIGHTER_STRIDE, ACC_SOUND) == mod) { snprintf(buf, n, "{\"f\":%d}", s); return; }
    uint32_t cap = weapon_capacity();
    for (uint32_t s = 0; s < cap && s < MAX_WEAPONS; s++) {
        uint32_t w = weapon_at((int)s);
        if (w && r32(w + WP_ACCESSOR + ACC_SOUND) == mod) { fx_owner_of_acc(w + WP_ACCESSOR, buf, n); return; }
    }
    // (not a fighter's nor a weapon's: maybe the module's own back pointer, as the effect module's +4, names an accessor)
    if (is_mem2(mod)) { fx_owner_of_acc(r32(mod + 4), buf, n); return; }
    snprintf(buf, n, "{}");
}

static void sndmod_hook_vtable(uint32_t mod, const char *who)
{
    if (!is_mem2(mod) || !is_mem2(r32(mod))) return;
    uint32_t vt = r32(mod);
    for (int i = 0; i < s_nsndmod_vts; i++) if (s_sndmod_vts[i] == vt) return;
    if (s_nsndmod_vts == (int)(sizeof s_sndmod_vts / sizeof s_sndmod_vts[0])) return;
    s_sndmod_vts[s_nsndmod_vts++] = vt;
    fprintf(stderr, "[probe] sound module %08x (%s), vtable %08x\n", mod, who, vt);
    for (int i = 0; i < SNDVT_MAX; i++) {
        uint32_t fn = r32(vt + 4 * (uint32_t)i);
        if (fn < 0x02000000u || fn >= 0x10000000u) continue;
        int want = s_sndvt;
        for (size_t k = 0; k < N_SNDMOD; k++) want |= k_sndmod[k].off == 4u * (uint32_t)i;
        if (!want) continue;
        int dup = 0;
        for (int j = 0; j < s_nsndmod_fn; j++) dup |= s_sndmod_fn[j].fn == fn;
        if (dup || s_nsndmod_fn == (int)(sizeof s_sndmod_fn / sizeof s_sndmod_fn[0])) continue;
        s_sndmod_fn[s_nsndmod_fn].fn = fn, s_sndmod_fn[s_nsndmod_fn].off = 4u * (uint32_t)i;
        s_nsndmod_fn++;
        H->add_hook(fn);
        if (s_sndvt) fprintf(stderr, "[probe] sound vtable %08x +0x%X %08x\n", vt, 4 * i, fn);
    }
}

// each tick: the vtables of the fighters' and weapons' sound modules not seen yet
static void sndmod_install(void)
{
    if (!ACC_SOUND) return;
    uint32_t base = fighter_base();
    for (int sl = 0; base && sl < SM4SH_FIGHTER_SLOTS; sl++) {
        if (!fighter_at(base, sl)) continue;
        uint32_t mod = module(base + (uint32_t)sl * SM4SH_FIGHTER_STRIDE, ACC_SOUND);
        if (!s_sndmod_vt && sl == 0 && is_mem2(mod)) s_sndmod_vt = r32(mod);
        sndmod_hook_vtable(mod, "fighter");
    }
    uint32_t cap = weapon_capacity();
    for (uint32_t sl = 0; sl < cap && sl < MAX_WEAPONS; sl++) {
        uint32_t w = weapon_at((int)sl);
        if (w) sndmod_hook_vtable(r32(w + WP_ACCESSOR + ACC_SOUND), "weapon");
    }
}

static void sndmod_flush(void)
{
    FILE *o = snd_out();
    for (int i = 0; i < s_nsndmod_pend; i++) if (o) fprintf(o, "%s,\"ret\":null}\n", s_sndmod_pend[i].row);
    s_nsndmod_pend = 0;
}

// 1 if addr was one of ours (entry or return site)
static int on_sndmod_hook(uint32_t addr, cemu_probe_cpu *cpu)
{
    FILE *o = snd_out();
    uint32_t sp = H->get_gpr(cpu, 1);
    int ours = 0;
    // a return site: the newest pending call with this site and stack pointer
    for (int i = 0; i < s_nsndmod_ret; i++) if (s_sndmod_ret[i] == addr) ours = 1;
    if (ours) {
        for (int i = s_nsndmod_pend - 1; i >= 0; i--) {
            if (s_sndmod_pend[i].ret != addr || s_sndmod_pend[i].sp != sp) continue;
            if (o) fprintf(o, "%s,\"ret\":\"%08X\"}\n", s_sndmod_pend[i].row, H->get_gpr(cpu, 3));
            memmove(&s_sndmod_pend[i], &s_sndmod_pend[i + 1], sizeof s_sndmod_pend[0] * (size_t)(s_nsndmod_pend - i - 1));
            s_nsndmod_pend--;
            break;
        }
    }
    int e = -1;
    for (int i = 0; i < s_nsndmod_fn && e < 0; i++) if (s_sndmod_fn[i].fn == addr) e = (int)s_sndmod_fn[i].off / 4;
    if (e < 0) return ours;
    if (s_tick < 0 || !o) return 1;
    const char *name = NULL;
    for (size_t k = 0; k < N_SNDMOD; k++) if (k_sndmod[k].off == 4u * (uint32_t)e) name = k_sndmod[k].name;
    uint32_t lr = H->get_spr(cpu, CEMU_PROBE_SPR_LR), lr2 = 0;
    if (sp >= 0x00800000u && sp < 0x50000000u) {
        uint32_t up = r32(sp);
        if (up >= 0x00800000u && up < 0x50000000u) lr2 = r32(up + 4);
    }
    char own[160], row[768];
    sndmod_owner(H->get_gpr(cpu, 3), own, sizeof own);
    snprintf(row, sizeof row, "{\"t\":%ld,\"ev\":\"sndmod\",\"fn\":\"%s\",\"off\":\"0x%X\",\"own\":%s,\"id\":\"%08X\",\"a\":[\"%08X\",\"%08X\",\"%08X\",\"%08X\",\"%08X\"],"
             "\"f1\":%.6g,\"lr\":\"%08X\",\"lr2\":\"%08X\"", s_tick, name ? name : "?", 4 * e, own, H->get_gpr(cpu, 4), H->get_gpr(cpu, 5),
             H->get_gpr(cpu, 6), H->get_gpr(cpu, 7), H->get_gpr(cpu, 8), H->get_gpr(cpu, 9), H->get_fpr(cpu, 1), lr, lr2);
    // the result at the caller's next instruction (lr): hook it once
    int known = 0;
    for (int i = 0; i < s_nsndmod_ret; i++) known |= s_sndmod_ret[i] == lr;
    if (!known && s_nsndmod_ret < (int)(sizeof s_sndmod_ret / sizeof s_sndmod_ret[0]) && lr >= 0x02000000u && lr < 0x10000000u) {
        s_sndmod_ret[s_nsndmod_ret++] = lr;
        H->add_hook(lr);
        known = 1;
    }
    if (!known || s_nsndmod_pend == (int)(sizeof s_sndmod_pend / sizeof s_sndmod_pend[0])) {
        fprintf(o, "%s,\"ret\":null}\n", row);
        return 1;
    }
    s_sndmod_pend[s_nsndmod_pend].ret = lr, s_sndmod_pend[s_nsndmod_pend].sp = sp;
    snprintf(s_sndmod_pend[s_nsndmod_pend].row, sizeof s_sndmod_pend[0].row, "%s", row);
    s_nsndmod_pend++;
    return 1;
}

// sndhook=ADDR,ADDR,... (research, with sndlog= / fxlog=): log r3..r10, lr and lr2 at these guest instructions, as "hk" rows
static uint32_t s_rhook[16];
static int s_nrhook;
static int on_rhook(uint32_t addr, cemu_probe_cpu *cpu)
{
    int k = 0;
    while (k < s_nrhook && s_rhook[k] != addr) k++;
    if (k == s_nrhook) return 0;
    FILE *o = snd_out();
    if (!o) return 1;   // (before the match too: t -1, the battle load's own calls)
    uint32_t sp = H->get_gpr(cpu, 1), lr2 = 0;
    if (sp >= 0x00800000u && sp < 0x50000000u && r32(sp) >= 0x00800000u && r32(sp) < 0x50000000u) lr2 = r32(r32(sp) + 4);
    fprintf(o, "{\"t\":%ld,\"ev\":\"hk\",\"pc\":\"%08X\",\"r\":[", s_tick, addr);
    for (int i = 3; i <= 10; i++) fprintf(o, "%s\"%08X\"", i > 3 ? "," : "", H->get_gpr(cpu, i));
    fprintf(o, "],\"f1\":%.6g,\"lr\":\"%08X\",\"lr2\":\"%08X\"}\n", H->get_fpr(cpu, 1), H->get_spr(cpu, CEMU_PROBE_SPR_LR), lr2);
    return 1;
}

// recdump=1: the first 0x60 bytes of the four player records
static void dump_records(const char *when)
{
    for (int p = 0; p < 4; p++) {
        const uint8_t *r = G(SM4SH_PLAYERS + SM4SH_PLAYER_STRIDE * p);
        fprintf(stderr, "[probe] record %d %s:", p, when);
        for (int i = 0; i < (s_recdump > 1 ? (int)SM4SH_PLAYER_STRIDE : 0x60); i++) fprintf(stderr, "%s%02x", i % 16 ? "" : " ", r[i]);
        fputc('\n', stderr);
    }
}

// Play mode's input watch (docs/PLAYTEST.md §15): whether the GamePad has input (Cemu's VPAD sample, the
// router's pad through Cemu's DSU client) and whether player 1's input source takes it, said in the emulator's log (lines
// "sm4sh probe: play: ...", which tools/emu_match.py repeats): the first GamePad input, the first input player 1 took, and
// a WARNING when the GamePad has had input for PLAY_WATCH_READS reads in a match while player 1's source stayed neutral.
// Presentation only: reads, never writes.
#define PLAY_WATCH_MASK 0xFFF0u   // A B X Y, the d-pad, L R ZL ZR (not + - Home)
#define PLAY_WATCH_READS 120      // GamePad reads with input (about 2 s held) before the warning
static struct { int vpad_any, src_any, warned; long reads_unanswered; double battle_at, warned_at; } s_watch;

static double wall_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void play_watch_vpad(const uint8_t *status)
{
    uint32_t hold = (uint32_t)status[0] << 24 | (uint32_t)status[1] << 16 | (uint32_t)status[2] << 8 | status[3];
    float sx, sy;
    uint32_t u = (uint32_t)status[0x0C] << 24 | (uint32_t)status[0x0D] << 16 | (uint32_t)status[0x0E] << 8 | status[0x0F];
    memcpy(&sx, &u, 4);
    u = (uint32_t)status[0x10] << 24 | (uint32_t)status[0x11] << 16 | (uint32_t)status[0x12] << 8 | status[0x13];
    memcpy(&sy, &u, 4);
    if (!(hold & PLAY_WATCH_MASK) && sx < 0.5f && sx > -0.5f && sy < 0.5f && sy > -0.5f) return;
    if (!s_watch.vpad_any) {
        s_watch.vpad_any = 1;
        fprintf(stderr, "sm4sh probe: play: the GamePad's first input (hold %08x, stick %.2f %.2f)\n", hold, (double)sx, (double)sy);
    }
    double now = wall_s();
    if (now - s_watch.battle_at > 0.5) return;   // (only in a match: player 1's source refreshed in the last 0.5 s)
    if (++s_watch.reads_unanswered < PLAY_WATCH_READS || (s_watch.warned && now - s_watch.warned_at < 10.0)) return;
    s_watch.warned = 1, s_watch.warned_at = now;
    fprintf(stderr, "sm4sh probe: play: WARNING: the GamePad has input (%ld reads) but player 1 %s: the match isn't taking your "
            "controller\n", s_watch.reads_unanswered, s_watch.src_any ? "hasn't taken any of it since" : "has never taken any");
}

static void play_watch_src(cemu_probe_cpu *cpu)
{
    uint32_t src = H->get_gpr(cpu, 31);
    if (r32(src + SRC_PORT) != 0) return;
    s_watch.battle_at = wall_s();
    uint32_t b = r32(src + SRC_BUTTONS) & ~GB_FLICK_JUMP;
    float sx = rf(src + SRC_STICK), sy = rf(src + SRC_STICK + 4);
    if (!b && sx < 0.5f && sx > -0.5f && sy < 0.5f && sy > -0.5f) return;
    s_watch.reads_unanswered = 0;
    if (!s_watch.src_any) {
        s_watch.src_any = 1;
        fprintf(stderr, "sm4sh probe: play: player 1 takes the GamePad's input (buttons %x, stick %.2f %.2f)\n", b, (double)sx, (double)sy);
    }
    if (s_watch.warned) {
        s_watch.warned = 0;
        fprintf(stderr, "sm4sh probe: play: player 1 takes the GamePad's input again\n");
    }
}

static void on_pad_refreshed(cemu_probe_cpu *cpu)
{
    if (s_play) {
        play_watch_src(cpu);
        return;
    }
    if (s_tick < 0) return;
    uint32_t src = H->get_gpr(cpu, 31);
    uint32_t port = r32(src + SRC_PORT);
    if (port < MAX_PORTS && s_notapjump[port]) w32(src + SRC_BUTTONS, r32(src + SRC_BUTTONS) & ~GB_FLICK_JUMP);
    if (port >= MAX_PORTS || !s_held[port].scripted) return;
    held_input *h = &s_held[port];
    // (a human port keeps its pad's tap-jump bit; "human" ports get it even with no Pro Controller connected, as the
    // trace runs have none: a connected pad's source has it, ADDRESSES.md "A second human")
    uint32_t flick = s_human[port] && !s_notapjump[port] ? GB_FLICK_JUMP : r32(src + SRC_BUTTONS) & GB_FLICK_JUMP;
    w32(src + SRC_BUTTONS, flick | h->buttons);
    wf(src + SRC_STICK, h->sx); wf(src + SRC_STICK + 4, h->sy);
    wf(src + SRC_CSTICK, h->cx); wf(src + SRC_CSTICK + 4, h->cy);
    wf(src + SRC_TRIGGER, h->l); wf(src + SRC_TRIGGER + 4, h->r);
}

// ---------------------------------------------------------------- probe ABI

static char *arg(const char *args, const char *key)
{
    size_t kl = strlen(key);
    for (const char *p = args; (p = strstr(p, key)); p += kl) {
        if ((p == args || p[-1] == ' ') && p[kl] == '=') {
            const char *v = p + kl + 1, *e = strchr(v, ' ');
            size_t n = e ? (size_t)(e - v) : strlen(v);
            char *s = malloc(n + 1);
            memcpy(s, v, n);
            s[n] = 0;
            return s;
        }
    }
    return NULL;
}

int cemu_probe_init(const cemu_probe_host *host, const char *args)
{
    H = host;
    if (host->abi != CEMU_PROBE_ABI) { fprintf(stderr, "sm4sh probe: Cemu probe ABI mismatch\n"); return 1; }
    char *v;
    if ((v = arg(args, "dev"))) dev_start(host, atoi(v));
    if ((v = arg(args, "script"))) {
        FILE *f = fopen(v, "rb");
        if (!f) { fprintf(stderr, "sm4sh probe: cannot open script %s\n", v); return 1; }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        s_script_text = calloc(1, n + 1);
        fread(s_script_text, 1, n, f);
        fclose(f);
    }
    if ((v = arg(args, "out"))) {
        s_out = fopen(v, "w");
        if (!s_out) { fprintf(stderr, "sm4sh probe: cannot write %s\n", v); return 1; }
    }
    if ((v = arg(args, "raw"))) s_raw = fopen(v, "wb");
    if ((v = arg(args, "cam")) && atoi(v)) s_cam = 1;   // research (SM4-CAM): the match camera per tick (write_camera)
    if ((v = arg(args, "scanvt"))) { s_scan_vt = (uint32_t)strtoul(v, 0, 0); s_scan_tick = strchr(v, '@') ? atol(strchr(v, '@') + 1) : 300; }
    if ((v = arg(args, "rawx"))) s_rawx = fopen(v, "wb");   // research: the modules past their first 0x400 bytes (dump_rawx)
    if ((v = arg(args, "systrace"))) { if (!strcmp(v, "auto")) s_systrace_auto = 1; else s_systrace = fopen(v, "w"); }
    if ((v = arg(args, "fxlog"))) { if (!strcmp(v, "auto")) s_fxlog_auto = 1; else s_fxlog = fopen(v, "w"); }
    if ((v = arg(args, "sndlog"))) { s_sndlog = fopen(v, "w"); if (!s_sndlog) { fprintf(stderr, "sm4sh probe: cannot write %s\n", v); return 1; } }
    if ((v = arg(args, "sndvt")) && atoi(v)) s_sndvt = 1;
    if ((v = arg(args, "sndhook")))
        for (char *q = (char *)v; *q && s_nrhook < 16; q = *q == ',' ? q + 1 : q) s_rhook[s_nrhook++] = (uint32_t)strtoul(q, &q, 0);   // research: hook every sound-module vtable entry (on_sndmod_hook)
    if ((v = arg(args, "wavticks"))) { s_wavticks = fopen(v, "w"); if (!s_wavticks) { fprintf(stderr, "sm4sh probe: cannot write %s\n", v); return 1; } }
    if ((v = arg(args, "ticks"))) s_max_ticks = atol(v);
    if ((v = arg(args, "seed"))) {
        if (!strcmp(v, "keep")) s_seed_mode = 0;
        else s_seed = (uint32_t)strtoul(v, 0, 0);
    }
    if ((v = arg(args, "menu")) && atoi(v)) sm4sh_menu_enable(host);
    if ((v = arg(args, "shottrigger"))) {
        snprintf(s_shot_trigger, sizeof s_shot_trigger, "%s", v);
        char *at = strchr(s_shot_trigger, '@');
        s_shot_tick = at ? atol(at + 1) : 0;
        if (at) *at = 0;
    }
    if ((v = arg(args, "cssstay"))) sm4sh_menu_css_stay(atol(v), arg(args, "csstrigger"));
    if ((v = arg(args, "direct")) && atoi(v)) s_direct = 1;
    if ((v = arg(args, "play")) && atoi(v)) s_play = 1;
    if ((v = arg(args, "park"))) snprintf(s_park_dir, sizeof s_park_dir, "%s", v);
    if ((v = arg(args, "parksecs"))) s_park_secs = atof(v);
    if ((v = arg(args, "scenes")) && atoi(v)) s_log_scenes = 1;
    if ((v = arg(args, "titlewait"))) s_title_wait_arg = atoi(v);
    if ((v = arg(args, "leave"))) s_leave_mode = atoi(v);
    if ((v = arg(args, "padlog")) && atoi(v)) s_padlog = 1;
    if ((v = arg(args, "marks"))) parse_marks(v);   // the playtest's place (place_frame)
    if ((v = arg(args, "placeseq"))) snprintf(s_place_seq, sizeof s_place_seq, "%s", v);
    if ((v = arg(args, "placelog")) && atoi(v)) s_placelog = 1;
    if ((v = arg(args, "padlive")) && atoi(v)) s_padlive = 1;
    if ((v = arg(args, "gamepadlog")) && atoi(v)) s_gamepad_log = 1;
    if ((v = arg(args, "recdump")) && atoi(v)) s_recdump = atoi(v);   // 2: the whole record
    if ((v = arg(args, "p2pad"))) s_p2pad = (int)strtol(v, 0, 0);
    if ((v = arg(args, "rulesdump")) && atoi(v)) s_rulesdump = 1;
    if ((v = arg(args, "rulepoke"))) snprintf(s_rulepoke, sizeof s_rulepoke, "%s", v);
    if ((v = arg(args, "memdump"))) snprintf(s_memdump, sizeof s_memdump, "%s", v);
    if ((v = arg(args, "mempoke"))) snprintf(s_mempoke, sizeof s_mempoke, "%s", v);
    if ((v = arg(args, "ui_ids")))
        sscanf(v, "%i,%i,%i,%i", &s_ui_ids[0], &s_ui_ids[1], &s_ui_ids[2], &s_ui_ids[3]);
    if ((v = arg(args, "batch"))) {
        char *list = slurp(v), *save = NULL;
        if (!list) { fprintf(stderr, "sm4sh probe: cannot read batch list %s\n", v); return 1; }
        for (char *line = strtok_r(list, "\n", &save); line && s_nbatch < MAX_BATCH; line = strtok_r(NULL, "\n", &save)) {
            char sc[1024], out[1024];
            long ticks;
            if (sscanf(line, "%1023s %1023s %ld", sc, out, &ticks) != 3) continue;
            s_batch[s_nbatch].script = strdup(sc), s_batch[s_nbatch].out = strdup(out), s_batch[s_nbatch].ticks = ticks;
            s_nbatch++;
        }
        if (!s_nbatch) { fprintf(stderr, "sm4sh probe: empty batch list\n"); return 1; }
        s_script_text = slurp(s_batch[0].script);   // checked and parsed at module load
        s_out = fopen(s_batch[0].out, "w");
        s_max_ticks = s_batch[0].ticks;
        if (!s_script_text || !s_out) { fprintf(stderr, "sm4sh probe: bad first batch test\n"); return 1; }
        s_batch_i = 0;
        if (s_systrace_auto) open_systrace(s_batch[0].out);
        if (s_fxlog_auto) open_fxlog(s_batch[0].out);
    }
    if (s_systrace_auto && !s_nbatch) { fputs("sm4sh probe: systrace=auto needs batch=\n", stderr); return 1; }
    if (s_fxlog_auto && !s_nbatch) { fputs("sm4sh probe: fxlog=auto needs batch=\n", stderr); return 1; }
    if (s_play) {
        if (!s_direct || !s_script_text || s_out || s_nbatch) {
            fputs("sm4sh probe: play=1 takes direct=1 and script=<path> (no out=, batch=)\n", stderr);
            return 1;
        }
        s_seed_mode = 0;
        return 0;
    }
    if (!dev_enabled && (!s_script_text || !s_out)) {
        fputs("sm4sh probe: need script=<path> and out=<path> (or dev=<port>)\n", stderr);
        return 1;
    }
    return 0;
}

void cemu_probe_module_loaded(const char *name, uint32_t text, uint32_t text_size, uint32_t data, uint32_t data_size, uint32_t crc)
{
    fprintf(stderr, "[probe] module %s text=%08x+%x data=%08x+%x crc=%08x\n", name, text, text_size, data, data_size, crc);
    if (strcmp(name, "cross_f")) return;
    if (!sm4sh_layout_select(crc) || text != 0x02000000u || data != 0x10000000u) {
        fprintf(stderr, "sm4sh probe: unsupported cross_f build (crc %08x); known: v16 776abb2b, v304 %08x\n", crc,
                SM4SH_V304_CRC);
        H->quit(3);
    }
    fprintf(stderr, "[probe] cross_f build %s\n", g_layout->build);
    if (s_script_text && parse_script()) H->quit(2);
    for (int i = 1; i < s_nbatch; i++) {    // fail early on a bad later script, then restore test 0
        if (load_test(i)) H->quit(2);
        if (i + 1 == s_nbatch && load_test(0)) H->quit(2);
    }
    if (s_play) {   // the demo takeover only (s_hooks_installed stays 0: no tracer)
        if (!SM4SH_DEMO_ENTRY) { fputs("sm4sh probe: play=1 needs v304 (1.1.7)\n", stderr); H->quit(3); }
        H->add_hook(SM4SH_SCENE_UPDATE);
        H->add_hook(SM4SH_DEMO_SETUP_CALL);
        H->add_hook(SM4SH_DEMO_RULES_CALL);
        H->add_hook(SM4SH_RULES_APPLY);
        H->add_hook(SM4SH_DEMO_SETUP_DONE);
        H->add_hook(SM4SH_PADCOPY_AFTER_REFRESH_A);   // (the input watch: play_watch_src)
        H->add_hook(SM4SH_PADCOPY_AFTER_REFRESH_B);
        fprintf(stderr, "[probe] play mode\n");
    } else if (s_out) {
        H->add_hook(SM4SH_SCENE_UPDATE);
        H->add_hook(SM4SH_PADCOPY_AFTER_REFRESH_A);
        H->add_hook(SM4SH_PADCOPY_AFTER_REFRESH_B);
        if (s_seed_mode) H->add_hook(SM4SH_SCENE_FACTORY);
        if ((s_fxlog || s_fxlog_auto) && SM4SH_FX_REQ) {
            H->add_hook(SM4SH_FX_REQ);
            H->add_hook(SM4SH_FX_FOLLOW);
            H->add_hook(SM4SH_FX_GLOBAL);
            H->add_hook(SM4SH_FX_CONTINUAL);
            H->add_hook(SM4SH_FX_KILL_KIND);
            H->add_hook(SM4SH_FX_DETACH_KIND);
            H->add_hook(SM4SH_FX_OFF);
        }
        if ((s_fxlog || s_fxlog_auto || s_sndlog) && SM4SH_FX_REQ) snd_hooks_install();
        for (int i = 0; i < s_nrhook; i++) H->add_hook(s_rhook[i]);
        if (s_systrace && SM4SH_MSC_SYS_CALL) {
            H->add_hook(SM4SH_MSC_SYS_CALL);
            H->add_hook(SM4SH_MSC_SYS_RET);
        }
        if (SM4SH_CUSTOM_SET_LOAD) H->add_hook(SM4SH_CUSTOM_SET_LOAD);
        if (s_direct) {
            if (!SM4SH_DEMO_ENTRY) { fputs("sm4sh probe: direct=1 needs v304 (1.1.7)\n", stderr); H->quit(3); }
            H->add_hook(SM4SH_DEMO_SETUP_CALL);
            H->add_hook(SM4SH_DEMO_RULES_CALL);
            H->add_hook(SM4SH_RULES_APPLY);
            H->add_hook(SM4SH_DEMO_SETUP_DONE);
        }
        s_hooks_installed = 1;
    }
    sm4sh_menu_module_loaded();
}

// The loadout written early (R8-S4-ARTS3): the set at SM4SH_CUSTOM_SET_LOAD reaches the MSC's variant callback, but the fighter's
// articles are set up before that call, so a variant's own weapon (the Gunner's grenade, bomb, stealth bomb) was never made.
// On every scene update before the match, each script fighter's entry object ([[0x102F7024] + 4 * entry + 0x24], the object
// 0x02E11B08 reads; ADDRESSES.md "Custom specials") gets the script's words as soon as it exists (all four words < 3 there).
#define SM4SH_ENTRY_TABLE 0x102F7024u
static void loadout_poke_early(void)
{
    uint32_t base = r32(SM4SH_ENTRY_TABLE);
    if (!base) return;
    static int logged[MAX_PORTS];
    for (int p = 0, n = 0; p < MAX_PORTS; p++) {
        if (g_setup.kind[p] < 0) continue;
        uint32_t e = (uint32_t)n++;
        if (s_loadout[p][0] < 0) continue;
        uint32_t obj = r32(base + 4 * e + 0x24);
        if (!obj || !readable(obj + 0x54 + 0xD8)) continue;
        uint32_t set = obj + 0x54 + 0xCC;
        int ok = 1, same = 1;
        for (int k = 0; k < 4; k++) {
            uint32_t v = r32(set + 4 * (uint32_t)k);
            if (v >= 3) ok = 0;
            if (v != (uint32_t)s_loadout[p][k]) same = 0;
        }
        if (!ok || same) continue;
        for (int k = 0; k < 4; k++) w32(set + 4 * (uint32_t)k, (uint32_t)s_loadout[p][k]);
        if (!logged[p]++) fprintf(stderr, "[probe] port %d (entry %u): custom specials written early at tick %ld (set %08x)\n", p, e, s_tick, set);
    }
}

int cemu_probe_hook(uint32_t addr, cemu_probe_cpu *cpu)
{
    if (addr == SM4SH_SCENE_UPDATE && SM4SH_CUSTOM_SET_LOAD && s_tick < 0) loadout_poke_early();
    if (dev_enabled && dev_hook_hit(addr, cpu)) return 0;
    if (addr == SM4SH_SCENE_UPDATE) {
        if (s_leave_step) return leave_step(cpu);   // a nested call of leaving the match has returned
        if (s_log_scenes) {   // scenes=1: every change of the updating scene's vtable (research: how matches start and end)
            uint32_t vt = r32(H->get_gpr(cpu, 3) + SCENE_VTABLE);
            static uint32_t last_vt;
            if (vt != last_vt) { fprintf(stderr, "[probe] scene vtable %08x -> %08x (scene %08x)\n", last_vt, vt, H->get_gpr(cpu, 3)); last_vt = vt; }
        }
        // direct: the first time the title sequence updates, run its demo start instead (this
        // update is skipped; the demo start returns to the main loop as the update would).
        if (s_direct && !s_direct_triggered && r32(H->get_gpr(cpu, 3) + SCENE_VTABLE) == SM4SH_VT_TITLE_SEQ)
            s_title_seq = H->get_gpr(cpu, 3);
        if (s_direct && !s_direct_triggered && s_title_after_leave && !s_leave_step) {
            // after leaving a match: let the game settle on the title for a while (any scene's updates count), then
            // run the demo start as a nested call from whichever update this is
            if (r32(H->get_gpr(cpu, 3) + SCENE_VTABLE) == SM4SH_VT_BATTLE || s_title_wait-- > 0) return sm4sh_menu_hook(addr, cpu);
            s_title_after_leave = 0;
            s_direct_triggered = 1;
            fprintf(stderr, "[probe] direct batch: starting the next match from the title (sequence %08x)\n", s_title_seq);
            s_resume_lr = H->get_spr(cpu, CEMU_PROBE_SPR_LR);
            s_resume_scene = H->get_gpr(cpu, 3);
            s_resume_sp = H->get_gpr(cpu, 1);
            s_leave_step = 3;
            guest_call(cpu, SM4SH_DEMO_ENTRY, s_title_seq, 0);
            return 1;
        }
        if (s_direct && !s_direct_triggered && r32(H->get_gpr(cpu, 3) + SCENE_VTABLE) == SM4SH_VT_TITLE_SEQ) {
            s_direct_triggered = 1;
            s_title_seq = H->get_gpr(cpu, 3);
            fprintf(stderr, "[probe] direct: starting the match from the title sequence\n");
            H->set_spr(cpu, CEMU_PROBE_SPR_PC, SM4SH_DEMO_ENTRY);
            return 1;
        }
        if ((s_park_dir[0] || s_park_secs > 0) && !s_parked && !s_leave_step && at_match_start(cpu)) park_hold();
        if (s_play && s_place_seq[0] && s_direct_triggered && !s_leave_step && r32(H->get_gpr(cpu, 3) + SCENE_VTABLE) == SM4SH_VT_BATTLE)
            place_frame(-1);
        if (s_hooks_installed && on_tick(cpu)) return 1;
        return sm4sh_menu_hook(addr, cpu);
    }
    if (s_fxlog && SM4SH_FX_REQ && (addr == SM4SH_FX_REQ || addr == SM4SH_FX_FOLLOW || addr == SM4SH_FX_GLOBAL || addr == SM4SH_FX_CONTINUAL ||
                    addr == SM4SH_FX_KILL_KIND || addr == SM4SH_FX_DETACH_KIND || addr == SM4SH_FX_OFF)) {
        on_fx_hook(addr, cpu);
        return 0;
    }
    if ((s_fxlog || s_sndlog) && on_snd_hook(addr, cpu)) return 0;
    if ((s_fxlog || s_sndlog) && s_sndmod_vt && on_sndmod_hook(addr, cpu)) return 0;
    if (s_nrhook && on_rhook(addr, cpu)) return 0;
    if (s_systrace && (addr == SM4SH_MSC_SYS_CALL || addr == SM4SH_MSC_SYS_RET)) {
        on_msc_sys(addr, cpu);
        return 0;
    }
    if (addr == SM4SH_PADCOPY_AFTER_REFRESH_A || addr == SM4SH_PADCOPY_AFTER_REFRESH_B) {
        on_pad_refreshed(cpu);
        return 0;
    }
    if (SM4SH_CUSTOM_SET_LOAD && addr == SM4SH_CUSTOM_SET_LOAD) {
        // a fighter's custom set (r3, 0x02E11B08's result; r29 the fighter, +8 its entry: the n-th script fighter)
        uint32_t set = H->get_gpr(cpu, 3), entry = r32(H->get_gpr(cpu, 29) + 8);
        for (int p = 0, n = 0; p < MAX_PORTS; p++) {
            if (g_setup.kind[p] < 0) continue;
            if ((uint32_t)n++ != entry || s_loadout[p][0] < 0) continue;
            for (int k = 0; k < 4; k++) w32(set + 0xCC + 4 * (uint32_t)k, (uint32_t)s_loadout[p][k]);
            fprintf(stderr, "[probe] port %d (entry %u): custom specials %d%d%d%d\n", p, entry, s_loadout[p][0] + 1, s_loadout[p][1] + 1,
                    s_loadout[p][2] + 1, s_loadout[p][3] + 1);
        }
        return 0;
    }
    if (s_direct && addr == SM4SH_DEMO_SETUP_CALL) {
        // bl setup(u8 ids[4] (r3), u32 per-player[4] (r4), count (r5), stage kind (r6), entrances (r7)):
        // the script's fighters, 2..4 players, its stage, and entrances (the demo sets r7 30% of
        // the time; a VS match always has them).
        uint32_t ids = H->get_gpr(cpu, 3), per = H->get_gpr(cpu, 4);
        int n = 0;
        for (int p = 0; p < 4; p++) {
            if (g_setup.kind[p] < 0) continue;
            int ui = s_ui_ids[n] ? s_ui_ids[n] : ui_id_of_kind(g_setup.kind[p]);
            if (ui < 0) { fprintf(stderr, "sm4sh probe: direct=1 has no character-select id for kind %d\n", g_setup.kind[p]); H->quit(2); }
            G(ids)[n] = (uint8_t)ui;
            w32(per + 4 * n, 0);
            n++;
        }
        H->set_gpr(cpu, 5, (uint32_t)n);
        H->set_gpr(cpu, 6, (uint32_t)sm4sh_stage_kind(g_setup.stage));
        H->set_gpr(cpu, 7, 1);
        if (getenv("SM4SH_PROBE_STAGE_TABLE")) {   // research: print the stage-name table (v304: 0x1041CE18), pointers or inline names
            for (int i = 0; i < 80; i++) {
                uint32_t p = r32(0x1041CE18u + 4u * (uint32_t)i);
                fprintf(stderr, "stagekind %d: %08x %s\n", i, p, readable(p) ? (const char *)G(p) : "-");
            }
        }
        return 0;
    }
    if (s_direct && addr == SM4SH_DEMO_RULES_CALL) {
        // bl demo_rules(0x19) -> the VS rules builder (as a bl: it returns after the original call)
        H->set_spr(cpu, CEMU_PROBE_SPR_LR, SM4SH_DEMO_RULES_CALL + 4);
        H->set_spr(cpu, CEMU_PROBE_SPR_PC, SM4SH_VS_RULES);
        return 1;
    }
    if (s_direct && addr == SM4SH_RULES_APPLY && H->get_spr(cpu, CEMU_PROBE_SPR_LR) == SM4SH_VS_RULES + 0x5C) {
        // apply(mode 0, rules) from the VS builder: it read the title's rule settings; make the
        // block the one the VS menus pass: +1 time 2 minutes, +0xC 1, +0x10 0xFF, +0x18 0x18.
        uint8_t *r = G(H->get_gpr(cpu, 4));
        if (s_memdump[0]) memdump(-1);
        if (s_rulesdump) {
            fprintf(stderr, "[probe] rules %08x before:", H->get_gpr(cpu, 4));
            for (int i = 0; i < 0x40; i++) fprintf(stderr, "%s%02x", i % 4 ? "" : " ", r[i]);
            fputc('\n', stderr);
        }
        r[1] = (uint8_t)(s_time_min > 0 ? s_time_min : 2), r[0xC] = 1, r[0x10] = 0xFF, r[0x1B] = 0x18;
        if (s_stocks > 0) {
            // the stock rule (the apply 0x03013858 reads +0 the rule: 0 time, 1 stock, 2 stamina; under the stock rule
            // +2 the stock count and +0xA the time limit in minutes, 0 none, into the battle rules' +0x10 and +0xC (frames))
            r[0] = 1, r[2] = (uint8_t)s_stocks, r[0xA] = (uint8_t)(s_time_min > 0 ? s_time_min : 0);
            fprintf(stderr, "[probe] rules: stock rule, %d stock(s), time %d min\n", s_stocks, r[0xA]);
        }
        for (const char *q = s_rulepoke; *q;) {   // research: OFF:VAL pairs
            unsigned off, val;
            if (sscanf(q, "%x:%x", &off, &val) == 2 && off < 0x100) r[off] = (uint8_t)val;
            q = strchr(q, ',');
            if (!q) break;
            q++;
        }
        return 0;
    }
    if (s_direct && addr == SM4SH_DEMO_SETUP_DONE) {
        // The player records as the VS menus leave them (diffed byte for byte against a
        // menu-driven Mario vs Fox): every player +0x2A 1, +0x2E 21 (the demo randomises it),
        // +0x54 0x80; P1 is the GamePad human: type (+2) 0, +9 0, +0xA 0, +0xF 0, +0x29 0x40,
        // +0x50..0x53 0, name "Player 1" (UTF-16 at +0xE8). Items as the script says.
        if (s_recdump) dump_records("before");
        for (int p = 0; p < 4; p++) {
            uint8_t *r = G(SM4SH_PLAYERS + SM4SH_PLAYER_STRIDE * p);
            if (r[2] == 2) continue;   // absent
            r[0x2A] = 1, r[0x2E] = 21, r[0x54] = 0x80;
            // a stock script: the player's stock count (+5; the character select's, 0 on the demo route: every fighter then
            // starts with none, a tie that goes to sudden death 97 ticks after GO; sudden death's own records have 1)
            if (s_stocks > 0) r[5] = (uint8_t)s_stocks;
        }
        uint8_t *r = G(SM4SH_PLAYERS);
        r[2] = 0, r[9] = 0, r[0xA] = 0, r[0xF] = 0, r[0x29] = 0x40;
        memset(r + 0x50, 0, 4);
        static const char name[] = "Player 1";
        memset(r + 0xE8, 0, 0x20);
        for (int i = 0; name[i]; i++) r[0xE8 + 2 * i + 1] = (uint8_t)name[i];
        for (int p = 1, n = 1; p < 4; p++) {   // the records are in fighter order: port p's is the n-th
            if (g_setup.kind[p] < 0) continue;
            if (s_human[p]) {
                uint8_t *q = G(SM4SH_PLAYERS + SM4SH_PLAYER_STRIDE * n);
                q[2] = 0, q[9] = (uint8_t)(s_p2pad >= 0 ? s_p2pad : n + 1), q[0x29] = 0x40;
                memset(q + 0x50, 0, 4);
                char pname[16];
                snprintf(pname, sizeof pname, "Player %d", n + 1);
                memset(q + 0xE8, 0, 0x20);
                for (int i = 0; pname[i]; i++) q[0xE8 + 2 * i + 1] = (uint8_t)pname[i];
            }
            n++;
        }
        if (s_recdump) dump_records("after");
        if (g_setup.items_off) memset(G(SM4SH_GAMEINFO + GI_ITEM_SWITCH), 0, GI_ITEM_SWITCH_SIZE);
        if (s_item_only)
            for (int m = 0; m < 2; m++)
                for (int k = 0; k < 6; k++) w32(SM4SH_GAMEINFO + GI_ITEM_SWITCH + 24 * m + 4 * k, s_item_bits[k]);
        if (s_item_freq >= 0) *G(SM4SH_GAMEINFO + GI_ITEM_SWITCH - 4) = (uint8_t)s_item_freq;
        if (s_play || s_ui_ids[0]) {   // what the game made of the character-select ids
            for (int p = 0; p < 4; p++) {
                uint8_t *q = G(SM4SH_PLAYERS + SM4SH_PLAYER_STRIDE * p);
                if (q[2] != 2) fprintf(stderr, "[probe] player %d: select id %#x -> kind %d (%s)\n", p, q[0], q[1], kind_name(q[1]) ? kind_name(q[1]) : "?");
            }
        }
        if (s_ui_ids[0]) H->quit(0);   // ui_ids= calibration: the records are all it wants
        return 0;
    }
    if (addr == SM4SH_SCENE_FACTORY) {
        // A new scene is being created: seed now, so everything the battle scene draws while it
        // loads (spawn points, CPU setup) is already deterministic. Seeded again at tick 0.
        if (s_tick < 0) seed_rng();
        return 0;
    }
    return sm4sh_menu_hook(addr, cpu);
}

void cemu_probe_vpad(int channel, uint8_t *status)
{
    sm4sh_menu_vpad(channel, status);
    if (dev_enabled) dev_on_vpad(channel, status);
    if (s_gamepad_log && channel == 0 && s_tick >= 0) fprintf(stderr, "[probe] vpad read at tick %ld\n", s_tick);
    if (s_play && channel == 0) play_watch_vpad(status);
    if (s_gamepad && channel == 0 && s_tick >= 0) {
        // "gamepad": the script's port 0 as the GamePad's raw sample (sticks -1..1 before the game's processing),
        // the newest of the samples VPADRead returned. Neutral until port 0's first line.
        const held_input *h = &s_held[0];
        uint32_t hold = h->pad;
        hold |= stick_bits(h->sx, h->sy, s_gamepad_prev, VPAD_STICK_L_LEFT, VPAD_STICK_L_RIGHT, VPAD_STICK_L_DOWN, VPAD_STICK_L_UP);
        hold |= stick_bits(h->cx, h->cy, s_gamepad_prev, VPAD_STICK_R_LEFT, VPAD_STICK_R_RIGHT, VPAD_STICK_R_DOWN, VPAD_STICK_R_UP);
        float f[4] = { h->sx, h->sy, h->cx, h->cy };
        uint32_t w[3] = { hold, hold & ~s_gamepad_prev, s_gamepad_prev & ~hold };
        for (int i = 0; i < 7; i++) {
            uint32_t u;
            if (i < 3) u = w[i]; else memcpy(&u, &f[i - 3], 4);
            status[4 * i] = u >> 24, status[4 * i + 1] = u >> 16, status[4 * i + 2] = u >> 8, status[4 * i + 3] = u;
        }
        s_gamepad_prev = hold;
    }
    if (s_padlog && channel == 0) {   // VPADStatus: hold (BE u32), then the sticks as BE floats at 0x0C
        static uint8_t last[0x1C];
        static long reads;
        reads++;
        if (memcmp(last, status, sizeof last)) {
            memcpy(last, status, sizeof last);
            float f[4];
            for (int i = 0; i < 4; i++) {
                const uint8_t *q = status + 0x0C + 4 * i;
                uint32_t u = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3];
                memcpy(&f[i], &u, 4);
            }
            fprintf(stderr, "sm4sh probe: padlog read %ld: hold %02x%02x%02x%02x L %.3f %.3f R %.3f %.3f\n", reads, status[0], status[1],
                    status[2], status[3], (double)f[0], (double)f[1], (double)f[2], (double)f[3]);
        }
    }
}
