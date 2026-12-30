// gcadapter.h — the official GameCube controller adapter (Wii U mode, WUP-028, 057e:0337) read
// directly, as Dolphin reads it (InputCommon/GCAdapter.cpp): raw report bytes and each port's origin,
// never SDL's per-axis auto-calibration (FRONTEND §3.9).
//
// SDL's own GameCube driver (SDL_hidapi_gamecube.c) remaps every axis between a running min/max
// (triggers from 40, sticks from 128±88) to the full int16 range, which scales a GameCube stick by
// ~1.4 and a trigger's travel to reach "full" long before the physical end. So while this reader is
// enabled, SDL's driver is switched off (SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE) and the adapter is opened
// through SDL's public hid API (libusb underneath, as SDL itself does). The read is synchronous: each
// tick's input_poll drains the reports queued since the last one and keeps the newest, so a tick
// always consumes the latest report (the adapter sends one every 8 ms, or faster if overclocked).
//
// If the adapter opens but sends nothing usable within a second and a half, the reader gives it
// back to SDL's driver (logged), so a pad keeps working, calibrated.
#pragma once
#include <SDL3/SDL.h>

#include "gcpad.h"

// Enable or disable the direct reader. Call before SDL_Init(SDL_INIT_GAMEPAD) to keep SDL's driver
// from claiming the adapter first; later calls hand it over at runtime.
void gcadapter_enable(bool on);
bool gcadapter_enabled(void);
// Reads whatever the adapter queued (opening it when it appears). Cheap when there is no adapter.
void gcadapter_poll(u64 now_ns);
// Port i's status as the console reports it (origin applied); false if nothing is plugged in there.
bool gcadapter_status(s32 port, GcStatus *out);
// The same, with every button pressed since the last take held in it (a press and release between two reads of the tick's pads:
// a frame of several ticks on a slow machine), and those presses then cleared. input_poll's read; the others read gcadapter_status.
bool gcadapter_status_take(s32 port, GcStatus *out);
// The port's raw bytes and its origin (the shell's calibration screen); false if nothing is plugged in.
bool gcadapter_raw(s32 port, GcRaw *raw, GcRaw *origin);
// The port's nine bytes in the newest report as the adapter sent them (status, the button bytes, the sticks, L, R); false if empty.
bool gcadapter_port_bytes(s32 port, u8 out[9]);
// The input log (inputlog.h, --input-log): each report's bytes per port when they change, and what SDL's hid list shows.
void gcadapter_set_log(bool on);
// Take the port's current state as its origin (what X+Y+Start held 3 s does): the shell's RE-ORIGIN.
bool gcadapter_reorigin(s32 port);
// Every report's ports with the time it was read (input.h "Time-stamped samples"): `fn` is called, under the reader's lock, for each
// connected port of each report, oldest first, `ns` the poll's time (SDL_GetTicksNS). NULL: none.
typedef void (*GcSampleFn)(s32 port, u64 ns, const GcStatus *st);
void gcadapter_set_sample_hook(GcSampleFn fn);
// The input sampler thread's read (input.c): what poll does but never opening or giving up the adapter, so each report is stamped within
// the thread's period. The reader is locked against itself: poll, pump and the queries may run on different threads.
void gcadapter_pump(u64 now_ns);
// Whether the adapter is open, and how many reports the last poll drained (latency logging).
bool gcadapter_open(void);
void gcadapter_shutdown(void);
