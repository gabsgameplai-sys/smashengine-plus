// prclient.h — the pad router as an input device (docs/PLAYTEST.md; tools/padrouter, padlink.h).
//
// While a playtest runs, tools/padrouter holds the GameCube adapter and streams its pads to whichever side is
// live. This is the app's end of that stream: a localhost UDP subscription ("SMPC" hellos every half second) and
// the newest "SMPR" datagram, drained synchronously at each tick's input poll as the adapter's reports are
// (gcadapter.c), so the router adds only its localhost hop. Its four ports take gamepad slots as the adapter's
// do (input.c), are listed on the device screen as PADROUTER PORT n and mapped per game by gcpad.h like a pad on
// the adapter. Beside the pads it carries the routing (whether this side is live: the app mutes itself while the
// emulator plays alone) and the session's marker count (a new marker is logged at the tick it arrives and shown
// on the HUD for a moment).
#pragma once
#include <stdio.h>

#include "padlink.h"

// On (LocalSettings.padrouter or --padrouter): subscribe on 127.0.0.1:`port` (0: PL_CLIENT_PORT). Off: say bye.
void prclient_enable(bool on, u16 port);
bool prclient_enabled(void);
// Read what the router sent since the last call (the newest wins) and keep the subscription alive.
void prclient_poll(u64 now_ns);
// Whether a router answered within the last second; its port i's pad (false if nothing is plugged in there or
// no router is heard from).
bool prclient_connected(void);
bool prclient_status(s32 port, GcStatus *out);
// Every datagram's pads with its arrival time (input.h "Time-stamped samples"): `fn` is called from prclient_poll for each connected port
// of each datagram, oldest first, `ns` on SDL's clock (SDL_GetTicksNS): the kernel's receive stamp where the socket gives one, else the
// poll's time. NULL: none. prclient_stamped: the last datagram had the kernel's stamp.
typedef void (*PrSampleFn)(s32 port, u64 ns, const GcStatus *st);
void prclient_set_sample_hook(PrSampleFn fn);
bool prclient_stamped(void);
// The routing: this side live (the pads are the player's) or not (neutral pads), and the router's mode.
bool prclient_live(void);
s32 prclient_mode(void);
// The newest marker's number (0: none yet).
u32 prclient_markers(void);
// Ask the router for a marker (the app's hotkey). Without a router, a local one is counted.
void prclient_mark(void);
// The router's CPU commands (the chord + a face button, `padrouter bot`; padlink.h PlBotOp), oldest first, each
// once: false when none is waiting. `lanes` a bit per player (P1 = bit 0).
bool prclient_bot_command(u8 *lanes, s32 *op);
// The router's place commands (the chord + Start, `padrouter place`, the hotkey; padlink.h PlRouter.place_seq): how
// many are waiting, taken all at once (one placement does for several). Not the one already there when this app
// subscribed. Without a router the hotkey counts a local one.
u32 prclient_place_take(void);
// Ask for a place (the app's hotkey): through the router when it is there (both sides place), else locally.
void prclient_place(void);
// The router's rotation commands (the C-stick's upper diagonals, `padrouter rotate`, the keys; padlink.h PlRouter.rotate_seq):
// the net steps waiting (next = +1, previous = -1), taken at once; not those already there when this app subscribed. Without a
// router the keys count their own.
s32 prclient_rotate_take(void);
// Ask for a rotation step (the app's keys): through the router when it is there (the emulator side follows), else locally.
void prclient_rotate(bool prev);
// The speed of this side (docs/PLAYTEST.md "Speed, pause and step"): the router's while it is heard (it holds the state, so both
// sides agree), else the keys' own. `step` 0..3 is 1x, 0.5x, 0.25x, 0.125x (padlink.h pl_speed_factor).
void prclient_speed(s32 *step, bool *paused);
// Single steps (paused) asked for since the last call, all at once: the app runs that many ticks. None the router sent before
// this app subscribed.
u32 prclient_step_take(void);
// A speed key: PL_CMD_SLOWER, PL_CMD_FASTER, PL_CMD_NORMAL (1x, running), PL_CMD_PAUSE (toggle), PL_CMD_STEP (one tick, pauses).
// Through the router when it is there (both sides act on it), else it changes this side's own state.
void prclient_speed_cmd(s32 cmd);
// The sound (docs/PLAYTEST.md "Sound"; padlink.h PlRouter.sound_off): whether this side is muted now (the router's state while it
// is heard, else this side's own), and the emulator's (1 muted, 0 heard, -1 unknown: no router). A mute zeroes the output only
// (audio.c: the master gain at 0, the mixer running), so nothing about the voices changes with it.
void prclient_sound_start(bool engine_off);   // --muted: this side's own state at the start (before or without a router)
bool prclient_sound_off(void);
s32 prclient_emu_sound_off(void);
// A side's sound toggled (PL_SIDE_ENGINE, PL_SIDE_EMU; the app's keys and buttons): through the router when it is there
// (it tells the emulator too), else this side's own (the emulator's then has no one to tell: nothing happens).
void prclient_sound_cmd(s32 side);
// This side's CPU lanes and those fighting now, for the router's status and log (sent at once when they change).
void prclient_set_bots(u8 cpu_lanes, u8 on);

// --- the tick lock (padlock.h, docs/PLAYTEST.md §10) ---
// In a verify session (--tick-lock) the router's pads for a match tick are fixed once for both sides: the emulator's
// probe and this app consume the same pad for the same match tick. Before each tick of a match the app asks:
typedef enum PrLock {
    PRLOCK_OFF,    // not locked (off, no router, or the router went silent): this tick reads the live stream as before
    PRLOCK_READY,  // this tick's row is in hand: prclient_status() answers from it until prclient_lock_end()
    PRLOCK_WAIT,   // the router holds this tick for the other side (it is behind): skip the tick, ask again next frame
} PrLock;
void prclient_lock_enable(bool on);   // call after prclient_enable(true, port)
bool prclient_lock_enabled(void);
// Match tick `tick` (0 = the match's first step; padlink.h) of the match numbered `match` (any value that changes when a
// new match begins). The router's answer may take a moment (the other side arriving at tick 0, a pacing hold): this waits
// up to ~1.5 ms, then says WAIT.
PrLock prclient_lock_tick(u32 match, u32 tick);
void prclient_lock_end(void);          // after the tick's input was read
void prclient_lock_log(FILE *f);       // a line per locked tick (padlock.h pllock_log_row; tests)
void prclient_lock_report(void);       // the totals, to the log
