// shellin.h — the shell's claim on this machine's input (FRONTEND §3.10). SDL-free, so it is unit
// tested (engine/frontend/tests/shellin.c); the app runs every tick's local frames through it before
// they reach the session (local play) or the wire (netplay).
//
// The rules, per local stream:
//   - while the shell is open every frame is neutral: nothing pressed in the shell reaches the sim;
//   - a button still held when the shell closes stays masked until it is released, so the A that
//     clicked RESUME doesn't land as a fresh press (a jab, a lock-in) in the session;
//   - L or R held with START held SHELL_SUMMON_TICKS ticks (0.5 s) summons the shell. While L or R is
//     held, START is kept from the session (a shorter hold never pauses the match or starts the CSS),
//     and it stays masked until START itself is released.
// L or R means the trigger's digital click or an analog press past SHELL_TRIGGER_ANALOG.
#pragma once
#include "pad.h"

#define SHELL_SUMMON_TICKS 30
#define SHELL_TRIGGER_ANALOG 200
#define SHELL_STREAMS 4

typedef struct ShellInput {
    u16 masked[SHELL_STREAMS];   // buttons kept from the session until released
    u32 hold[SHELL_STREAMS];     // ticks L/R + START have been held
} ShellInput;

// Filter one tick's local frames in place (n <= SHELL_STREAMS). Returns true on the tick the combo
// summons the shell (the caller opens it; the frames are already filtered).
bool shellin_filter(ShellInput *si, bool shell_open, PadFrame *pads, s32 n);
