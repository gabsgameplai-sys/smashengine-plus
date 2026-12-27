// padlink.h — the pad router's wire formats and routing rules (docs/PLAYTEST.md; tools/padrouter).
//
// tools/padrouter owns the GameCube adapter (one process can hold the USB device at a time) and forwards
// every report, at once, to whichever side of a playtest is live: our app, an emulator, or both. This file
// is everything about that which can be tested without a socket or a USB device:
//   - PlRouter: the routing (engine | emulator | mirror; the side that isn't live gets a neutral pad), the
//     pad combos that switch it and drop markers, and the masking that keeps a combo out of the games;
//   - the router's own datagram ("SMPR", router -> our app and the mupen64plus plugin) and a client's
//     hello ("SMPC", client -> router: subscribe, ask for a marker);
//   - the Cemuhook DSU protocol's server half (Dolphin's DualShockUDPClient, Cemu's DSUController,
//     Eden's "cemuhookudp" engine all read it), with a GameCube pad laid out on the DualShock's buttons,
//     and the client-side decode those emulators do (the tests check the round trip through each);
//   - a GameCube pad as an N64 pad (the mupen64plus plugin), the way our app maps one for SSB64, so the
//     same physical press does the same thing on both sides of a playtest.
// SDL-free and socket-free (the app, tools/padrouter and the mupen64plus plugin compile it alike).
//
// Pads travel as the console's PADStatus (gcpad.h GcStatus: sticks signed about the controller's origin,
// triggers above theirs, the triggers' clicks as PAD_L / PAD_R), the router having applied each port's
// origin as our app's direct reader does (gcpad_port_update: the first report after a connect, X+Y+Start
// held 3 s).
#pragma once
#include "gcpad.h"

#define PL_PORTS 4
#define PL_DSU_PORT 26760       // the DSU server (the protocol's customary port: every emulator's default)
#define PL_CLIENT_PORT 26761    // the router's stream to our app and the N64 plugin ("SMPR")
#define PL_CONTROL_PORT 26762   // `padrouter switch|mark|status|quit` (text over UDP, localhost)

typedef struct PlPad {
    bool connected;
    GcStatus st;
} PlPad;

// --- routing ---------------------------------------------------------------------------------------

typedef enum PlMode { PL_TO_ENGINE, PL_TO_EMU, PL_TO_MIRROR, PL_MODE_COUNT } PlMode;
extern const char *const kPlModeNames[PL_MODE_COUNT];   // "engine", "emu", "mirror"
s32 pl_mode_parse(const char *s);                       // -1 if not one (also "emulator", "both")

// The combos, from any port: the "router chord" L + R (both triggers' clicks) + Z, then a D-pad direction
// or a face button (or Start) held with it for PL_COMBO_NS fires once per hold:
//   up      switch: engine <-> emulator (from mirror: the side that was live before it)
//   down    mirror on / off
//   left    a marker (a numbered note in the session's logs; our app shows it for a moment)
//   right   the sound (PlRouter.sound_off): both sides heard -> the emulator alone -> our app alone -> both again (from
//           both muted: both heard), so one side's sound effects can be listened to without the other's
// or a face button, for the CPU players (our app's bot, bot.h, and the emulator's own CPU through its probe, the
// PL_ROLE_EMU_CPU client; docs/PLAYTEST.md: idle by default in a verify session), each a toggle between fighting
// and standing still:
//   B       P2's CPU      X   P3's CPU      Y   P4's CPU
//   A       every CPU: all fighting if any stands, else all standing
// and Start: "place" (`padrouter place`, F8 in our app): every fighter of both sides goes to its mark (data/playtest/marks.toml),
// standing, so the sides can be compared from the same state; place_seq counts them (PlRouter.place_seq).
// and the C-stick's two upper diagonals, the rotation (docs/PLAYTEST.md "Rotating the opponents"): up-right = the next three
// opponents, up-left = the previous three (`padrouter rotate [next|prev]`, Shift+F8 / Ctrl+F8 in our app; rotate_seq counts them).
// The chord alone is ordinary play (a shield grab with both triggers), so it passes through; once a
// D-pad direction or a face button joins it, that port's pad reads neutral on both sides until L, R and Z
// are all let go. Two of them at once (a diagonal, B with X) are no combo.
#define PL_COMBO_NS 500000000ull
#define PL_STEP_FIRST_NS 150000000ull    // paused: C-stick right steps once after this long held ...
#define PL_STEP_REPEAT_NS 160000000ull   // ... and again this often while it stays held (6.25 steps a second)
#define PL_CSTICK_ON 50                  // a C-stick direction: the dominant axis past this (of about 76 at the gate) ...
#define PL_CSTICK_OFF 25                 // ... and the other axis within this (no diagonals)
#define PL_CSTICK_DIAG 40                // the upper diagonals (the rotation): both axes past this
#define PL_SPEED_STEPS 4                 // 1x, 0.5x, 0.25x, 0.125x
#define PL_STEP_MAX 200                  // `padrouter step N`: N at most (the stream's counter is a u8)
#define PL_CHORD (PAD_L | PAD_R | PAD_Z)

enum { PL_EV_SWITCH = 1u, PL_EV_MARKER = 2u, PL_EV_BOT = 4u, PL_EV_PLACE = 8u, PL_EV_SPEED = 16u, PL_EV_SOUND = 32u, PL_EV_ROTATE = 64u };

// The C-stick combos' keys: PlRouter.port[].key is a PAD_* button, or PL_KEY_C | direction for the C-stick (no button is that high)
enum { PL_CS_NONE, PL_CS_LEFT, PL_CS_RIGHT, PL_CS_UP, PL_CS_DOWN, PL_CS_UPRIGHT, PL_CS_UPLEFT };
#define PL_KEY_C 0x10000u
// The C-stick direction a pad's stick is held in (a PL_CS_*), PL_CS_NONE for none or a diagonal.
s32 pl_cstick_dir(const GcStatus *s);

// The speed steps: factor 1, 0.5, 0.25, 0.125 of the games' normal rate.
float pl_speed_factor(s32 step);
const char *pl_speed_name(s32 step);   // "1x", "0.5x", "0.25x", "0.125x"
s32 pl_speed_parse(const char *s);     // "1", "0.5", "0.25", "0.125" ("x" after is fine); -1 if not one

// A CPU command (the face-button combos, `padrouter bot`): for each lane of a mask, on / off / toggle. A toggle of
// several lanes at once means "all on if any is off, else all off" (the app, which knows their states, decides).
typedef enum PlBotOp { PL_BOT_NONE, PL_BOT_ON, PL_BOT_OFF, PL_BOT_TOGGLE, PL_BOT_OP_COUNT } PlBotOp;
extern const char *const kPlBotOpNames[PL_BOT_OP_COUNT];   // "", "on", "off", "toggle"
s32 pl_bot_op_parse(const char *s);                        // -1 if not one
#define PL_BOT_ALL 0x0Fu                                    // every lane (the app skips those that aren't CPUs)
// A client applying a command: `live` (a bit per lane, fighting) after `op` on `lanes`, given its CPU lanes
// `cpu_lanes` (others are skipped). A toggle of several of its lanes: all on if any is off, else all off.
u8 pl_bot_apply(u8 cpu_lanes, u8 live, u8 lanes, s32 op);
// The lanes (a bit per lane, P1 = bit 0) a face button names with the chord; 0 for anything else.
u8 pl_combo_bot_lanes(u16 button);

// The sides of a playtest, for the sound (PlRouter.sound_off; `padrouter sound engine|emu ...`).
typedef enum PlSide { PL_SIDE_ENGINE, PL_SIDE_EMU, PL_SIDES } PlSide;
extern const char *const kPlSideNames[PL_SIDES];   // "engine", "emu"

typedef struct PlRouter {
    u8 mode;            // PlMode
    u8 last_single;     // PL_TO_ENGINE or PL_TO_EMU: where mirror off returns to
    u32 markers;        // markers dropped so far (the newest one's number)
    // the newest CPU command (sent in every SMPR until the next; bot_seq counts them, so a client applies each once)
    u8 bot_seq, bot_lanes, bot_op;
    u8 place_seq;       // "place" commands so far (wraps; a client applies each new value once, as with bot_seq)
    u32 places;         // the same, not wrapped (the router's log and session.json)
    // the opponents' rotation (docs/PLAYTEST.md "Rotating the opponents"): each command advances rotate_seq (wraps) and sets
    // rotate_prev (the newest one's direction); rotate_net is the batch position, next minus previous (not wrapped), which
    // `status` prints so a tool that restarts an emulator's match can follow it
    u8 rotate_seq, rotate_prev;
    s32 rotate_net;
    u32 rotates;        // the commands, not wrapped
    // the speed of both sides (docs/PLAYTEST.md): the router holds it, so the sides always agree
    u8 speed;           // step 0..PL_SPEED_STEPS-1 (1x, 0.5x, 0.25x, 0.125x)
    u8 paused;          // 0 / 1
    u8 step_seq;        // single steps asked for so far, while paused (wraps; a client takes each new value once, as place_seq)
    u32 speed_changes;  // changes so far (speed, pause, steps asked: the router's log)
    u32 steps;          // the steps, not wrapped
    // the sound of each side (docs/PLAYTEST.md "Sound"): the router holds it, as the speed, and tells each client its side's
    // (PL_F_SOUND_OFF) and the other's (PL_F_OTHER_SOUND_OFF); the emulator side also through its live hook (padrouter
    // --emu-sound). Until a sound command or a start state (sound_set), the old automatic rule: our app is quiet while
    // the emulator is live alone, the emulator always heard. The mute zeroes a side's output only: its mixer keeps running.
    u8 sound_set;
    u8 sound_off[PL_SIDES];
    u32 sound_changes;  // sound commands that changed anything (the router's log)
    struct {
        u32 key;        // the D-pad direction or face button (PAD_*), or the C-stick direction (PL_KEY_C | PL_CS_*), held with the chord (0 none)
        u64 since;      // when it began
        bool fired;     // this hold already fired
        bool masking;   // the pad reads neutral until the chord is released
        u64 last_fire;  // the key's last firing this hold (a paused C-stick right repeats from it)
        bool repeating; // this hold's firing is the repeating step (not the 0.5 s combo)
    } port[PL_PORTS];
} PlRouter;

void plr_init(PlRouter *r, s32 mode);
void plr_set_mode(PlRouter *r, s32 mode);
// One adapter report's worth: the combos (events returned as PL_EV_* bits), then each side's pads, live or
// neutral (a neutral pad keeps `connected`, so the side's controller doesn't vanish).
u32 plr_update(PlRouter *r, const PlPad in[PL_PORTS], u64 now_ns, PlPad engine_out[PL_PORTS], PlPad emu_out[PL_PORTS]);
u32 plr_mark(PlRouter *r);   // a marker from outside the pads (the CLI, our app's hotkey): its number
void plr_place(PlRouter *r);   // a place command (the Start combo calls it too): place_seq advances
void plr_rotate(PlRouter *r, bool prev);   // a rotation command (the C-stick's upper diagonals call it too)
void plr_bot(PlRouter *r, u8 lanes, s32 op);   // a CPU command (the combos call it too): bot_seq advances
// The speed commands (the C-stick combos call them too). Each returns true when it changed anything.
bool plr_speed_slower(PlRouter *r);            // one step slower (not while paused: nothing to do)
bool plr_speed_faster(PlRouter *r);            // one step faster (the combo steps instead while paused)
bool plr_speed_set(PlRouter *r, s32 step);     // a step (the CLI); the paused flag stays
bool plr_speed_normal(PlRouter *r);            // 1x and running
bool plr_pause_toggle(PlRouter *r);
bool plr_pause_set(PlRouter *r, bool paused);
bool plr_step(PlRouter *r, s32 n);             // n game ticks (1..PL_STEP_MAX): pauses first if running
// The sound commands (the D-pad right combo cycles). Each returns true when a side's sound changed.
bool plr_sound_off(const PlRouter *r, s32 side);     // the side's sound is off now (the automatic rule until sound_set)
bool plr_sound_set(PlRouter *r, s32 side, bool off); // explicit from now on
bool plr_sound_toggle(PlRouter *r, s32 side);
bool plr_sound_cycle(PlRouter *r);                   // both -> emulator alone -> our app alone -> both
const char *plr_sound_name(const PlRouter *r);       // "both", "emu only", "engine only", "none"
bool plr_engine_live(const PlRouter *r);
bool plr_emu_live(const PlRouter *r);

// --- the router's stream ("SMPR") ------------------------------------------------------------------
//
//   0  "SMPR"   4 u8 version (1)   5 u8 flags (PL_F_*, the speed step and the paused bit too)   6 u8 mode (PlMode)   7 u8 bot_seq
//   8  u32 seq   12 u32 markers   16 u64 router clock (ns since it started)
//   24 per port: u8 connected, s8 sx sy cx cy, u8 l r, u16 buttons (PAD_*), u8 bot op (PlBotOp)   (10 bytes x 4)
// Little-endian. A client reads only the newest datagram's pads; the newest CPU command (bot_seq and each lane's
// op, PL_BOT_NONE for a lane it leaves alone) rides in every datagram until the next, and a client applies it when
// bot_seq changes (not on the first datagram it hears: that command is older than the client). Bytes 7 and the
// ports' last were 0 before (an old router: no command ever).
// place_seq (a u8, the same rule) rides in the HIGH nibbles of port 0's (its low nibble) and port 1's (its high nibble)
// bot-op byte; the bot ops are 0..3 and use the low nibble. An old router sent 0 there (no place, ever). The router and
// its clients are built together, so an older client is not a case (it would read those ports' ops as none).
// The speed (PlState.speed, paused, step_seq): flags bits 2-3 the step (PL_F_SPEED_SHIFT), bit 4 paused (PL_F_PAUSED); the
// step counter (a u8, the same rule as place_seq) in the HIGH nibbles of port 2's (its low nibble) and port 3's (its high
// nibble) bot-op bytes. An older router sent 0 in all of them: 1x, running, no step, ever; an older client ignores them.
// The rotation (PlState.rotate_seq): flags bit 7 the newest command's direction (PL_F_ROTATE_PREV), the counter (a u8, the same
// rule) in bits 2-3 of the four ports' bot-op bytes (two bits a port, port 0 the lowest; the bot ops are 0..3 and use bits 0-1).
// A client taking the speed applies the newest datagram's state at once and counts steps as the difference of step_seq
// from the last one it saw (not those before it subscribed).

#define PL_STATE_SIZE 64
#define PL_HELLO_SIZE 12
enum { PL_F_LIVE = 1u,   // the pads are live for this client (else they are the neutral ones)
       PL_F_MUTE = 2u,   // the other side is live alone: a client with sound may go quiet
       PL_F_SPEED_SHIFT = 2, PL_F_SPEED_MASK = 0x0Cu,   // the speed step (0..3)
       PL_F_PAUSED = 0x10u,   // paused (both sides: every client; PL_F_LIVE says nothing about it)
       PL_F_SOUND_OFF = 0x20u,         // this client's side is muted (PlRouter.sound_off: our app zeroes its output)
       PL_F_OTHER_SOUND_OFF = 0x40u,   // the other side is muted (our app's HUD shows both)
       PL_F_ROTATE_PREV = 0x80u };     // the newest rotation command went back (PlRouter.rotate_prev)

typedef struct PlState {
    u8 flags, mode;
    u8 bot_seq, bot_op[PL_PORTS];
    u8 place_seq;
    u8 rotate_seq, rotate_prev;   // the rotation (flag bit 7 and the ports' bot-op bits 2-3)
    u8 speed, paused, step_seq;   // the speed state (flags bits 2-4 and port 2/3's high nibbles)
    u32 seq, markers;
    u64 clock_ns;
    PlPad pad[PL_PORTS];
} PlState;

void pl_state_write(u8 out[PL_STATE_SIZE], const PlState *s);
bool pl_state_read(const u8 *buf, s32 n, PlState *s);

//   0  "SMPC"   4 u8 version (1)   5 u8 role (PL_ROLE_*)   6 u8 cmd (PL_CMD_*)   7 u8 bots   8 u32 client id
// A client sends PL_CMD_HELLO at least every PL_HELLO_EVERY_NS; the router drops it after PL_CLIENT_TIMEOUT_NS.
// `bots` (our app, an emulator probe): its CPU lanes in the high nibble and those fighting now in the low one (P1 =
// bit 0), for the router's `status` and log; 0 from a client with none (or an older one).
// Roles: our app; the emulator's pad client (the mupen64plus plugin: the emulator side's pads); an emulator probe
// that only takes the CPU commands for the emulator's own CPUs (probes/dolphin's Melee probe: prcpu.h).
typedef enum PlRole { PL_ROLE_ENGINE, PL_ROLE_EMU, PL_ROLE_EMU_CPU, PL_ROLE_COUNT } PlRole;
typedef enum PlCmd { PL_CMD_HELLO, PL_CMD_MARK, PL_CMD_BYE, PL_CMD_PLACE,
                     PL_CMD_SLOWER, PL_CMD_FASTER, PL_CMD_NORMAL, PL_CMD_PAUSE, PL_CMD_STEP,   // (our app's F-keys: speed)
                     PL_CMD_SOUND_ENGINE, PL_CMD_SOUND_EMU,
                     PL_CMD_ROTATE_NEXT, PL_CMD_ROTATE_PREV } PlCmd;   // (our app's rotation keys)   // (our app's mute keys and buttons: that side's sound toggled)
#define PL_HELLO_EVERY_NS 500000000ull
#define PL_CLIENT_TIMEOUT_NS 3000000000ull

typedef struct PlHello {
    u8 role, cmd;
    u32 id;
    u8 bots;
} PlHello;

void pl_hello_write(u8 out[PL_HELLO_SIZE], const PlHello *h);
bool pl_hello_read(const u8 *buf, s32 n, PlHello *h);

// --- the tick lock ("SMPT" / "SMPK"; docs/PLAYTEST.md §10) -------------------------------------------
//
// In a verify session the router fixes each match tick's pads once, for both sides. A side asks for tick k of its
// match epoch (SMPT) at the moment its game consumes a pad; the FIRST side to ask for (epoch, k) fixes the row (the
// router samples its routed pads for both sides at that instant: the leader has no added latency) and the other
// side gets that same row when it reaches tick k, however late (the follower is exact). The router answers with the
// row (SMPK, kind ROW) or, while it holds the request to keep the sides within PL_LOCK_LEAD ticks of each other (the
// faster side waits for the slower; the match's first tick waits for the other side to arrive), with a keep-alive
// (kind HOLD) every PL_LOCK_ALIVE_NS. A client that hears nothing for PL_LOCK_DEAD_NS has lost the router and plays
// live (padlock.h). Ticks are the match ticks of the traces (tick 0: the first tick the fighters exist, before
// Ready/GO); an epoch counts a side's matches (its first is 1).
//   SMPT  0 "SMPT"  4 u8 version (1)  5 u8 role (PL_ROLE_ENGINE | PL_ROLE_EMU)  6 u8 flags (PL_TQ_*)  7 u8 0
//         8 u32 client id  12 u32 epoch  16 u32 tick  20 u32 request number (echoed)
//   SMPK  0 "SMPK"  4 u8 version (1)  5 u8 kind (PL_TK_*)  6 u8 flags (PL_TKF_*)  7 u8 0
//         8 u32 epoch  12 u32 tick  16 u32 request number  20 u32 row age at the reply, microseconds (0: just fixed)
//         24 u64 router clock ns  32 per port 10 bytes as SMPR's  (72 bytes)
#define PL_TICKREQ_SIZE 24
#define PL_TICKROW_SIZE 72
#define PL_LOCK_LEAD 0                       // ticks the earlier side may be ahead of the other (padrouter --lock-lead): 0 = in step, no added latency
#define PL_LOCK_ALIVE_NS 100000000ull        // a held request's keep-alive period
#define PL_LOCK_DEAD_NS 1000000000ull        // no datagram this long from the router: it is gone
enum { PL_TQ_BYE = 1u };                     // "I have left the lock" (a match ended, a client quit)
typedef enum PlTickKind { PL_TK_ROW, PL_TK_HOLD } PlTickKind;
enum { PL_TKF_FIRST = 1u,   // this request fixed the row (the leader)
       PL_TKF_LIVE = 2u,    // this side is live (else the pads in the row are the neutral ones)
       PL_TKF_STALE = 4u }; // the row was older than the lock allows: these are the live pads instead, not the table's

typedef struct PlTickReq {
    u8 role, flags;
    u32 id, epoch, tick, seq;
} PlTickReq;
typedef struct PlTickRow {
    u8 kind, flags;
    u32 epoch, tick, seq, age_us;
    u64 clock_ns;
    PlPad pad[PL_PORTS];
} PlTickRow;
void pl_tickreq_write(u8 out[PL_TICKREQ_SIZE], const PlTickReq *r);
bool pl_tickreq_read(const u8 *buf, s32 n, PlTickReq *r);
void pl_tickrow_write(u8 out[PL_TICKROW_SIZE], const PlTickRow *r);
bool pl_tickrow_read(const u8 *buf, s32 n, PlTickRow *r);

// A pad as the original games' consoles take it, for the probes that write it into the game (the trace probes'
// per-tick injection): the GameCube's PADStatus button bits (Dolphin's PAD_BUTTON_*: the Wii's GameCube pad
// interface too) and, for the N64 game, the controller's button-hold bits (include/PR/os_cont.h).
u16 pl_pad_hw_buttons(const GcStatus *s);   // A B X Y Start Z R L D-pad; the triggers' clicks are L / R
u16 pl_n64_hold(const PlPad *p);            // pl_n64_buttons' buttons as the game's button_hold (A 0x8000 ... C-right 1)
s8 pl_n64_stick(const PlPad *p, s32 axis);  // pl_n64_buttons' stick (axis 0: x, 1: y)

// --- DSU (Cemuhook UDP, protocol 1001) --------------------------------------------------------------
//
// The GameCube pad on the DualShock layout (docs/PLAYTEST.md has each emulator's mapping of it):
//   A Cross, B Square, X Circle, Y Triangle, Z R1, Start Options, D-pad D-pad
//   L / R analog            L2 / R2 trigger bytes (0..255 above the trigger's rest)
//   L / R click             L3 / R3 (Dolphin's digital trigger: the real click, never an analog threshold)
//   L2 / R2 digital bits    the click, or the analog value past PAD_CLICK_ANALOG (Eden reads triggers as
//                           buttons only: ZL / ZR)
//   sticks                  128 + v, y up = higher (DSU's convention); a negative v is stored as
//                           128 + round(v * 128 / 127) so Dolphin's DSU input, which divides the negative
//                           half by 128 and maps it back over 127, hands the game v exactly
// Each button's analog byte (Dolphin reads most buttons through those) is 255 pressed, 0 released.

#define DSU_PROTOCOL 1001
#define DSU_HEADER 16
#define DSU_PAD_DATA_SIZE 100
#define DSU_PORT_INFO_SIZE 32
#define DSU_VERSION_SIZE 24
enum { DSU_MSG_VERSION = 0x100000u, DSU_MSG_PORTS = 0x100001u, DSU_MSG_DATA = 0x100002u };

u32 dsu_crc32(const u8 *p, size_t n);

// A client's request: its type, and for PORTS the pad ids asked about, for DATA the registration
// (flags 0: every pad, 1: pad `pad`, 2: by MAC, which this server treats as every pad).
typedef struct DsuRequest {
    u32 type;
    u32 count;
    u8 pads[4];
    u8 flags, pad;
} DsuRequest;
bool dsu_parse_request(const u8 *buf, s32 n, DsuRequest *rq);

s32 dsu_write_version(u8 *out, u32 server_id);
s32 dsu_write_port_info(u8 *out, u32 server_id, u8 pad_id, bool connected);
s32 dsu_write_pad_data(u8 *out, u32 server_id, u8 pad_id, const PlPad *p, u32 counter, u64 time_us);

// The client side, for tests and diagnostics (padrouter --dsu-probe): a server's message checked and
// decoded into the DSU fields the emulators read.
typedef struct DsuPadData {
    u8 pad_id, state;
    u8 buttons1, buttons2;   // state1: share L3 R3 options up right down left (bit 0 up); state2: L2 R2 L1 R1 tri circ cross sq
    u8 lx, ly, rx, ry;
    u8 analog[12];           // dpad L D R U, square cross circle triangle, R1 L1, R2 L2 (the wire's order)
    u32 counter;
} DsuPadData;
bool dsu_read_pad_data(const u8 *buf, s32 n, DsuPadData *d);
// Builds a client request (VersionRequest, ListPorts for pads 0..3, or a PadDataRequest for every pad).
s32 dsu_write_request(u8 *out, u32 client_id, u32 type);

// What each emulator makes of the DSU stick byte, as the game would get it (docs/PLAYTEST.md; the tests
// round-trip through them): Dolphin's GameCube pad value (its DSU input, then GCPad's MapFloat), centred.
s32 dsu_dolphin_stick(u8 b);

// --- N64 (the mupen64plus plugin) -------------------------------------------------------------------
//
// mupen64plus's BUTTONS word (m64p_plugin.h): bits 0..3 D-pad R L D U, 4 Start, 5 Z, 6 B, 7 A, 8..11 C R L D U,
// 12 R, 13 L, 16..23 stick x, 24..31 stick y. The GameCube pad maps as our app maps it for SSB64 (input.c's
// GameCube pad, ssb64_game.c input_from_pad, the C-buttons C-stick mode): the stick scaled so 80 is full
// tilt then into the game's +-80; A, B, Start; Z = Z or L (L: the click or the analog past PAD_CLICK_ANALOG);
// R = R (likewise); X, Y and C-stick up = C up; the C-stick's dominant direction past half = its C button;
// D-pad up = D up + L (the taunt), the other directions the D-pad's.
u32 pl_n64_buttons(const PlPad *p);
