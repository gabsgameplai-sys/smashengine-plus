// inputlog.h — the input log a player turns on to show us what their controller sends (--input-log, FRONTEND §3.9
// "The input log"; the player's steps are in the Windows README's "Controller trouble"). SDL-free: the lines' text and
// when one is due are here, unit-tested headless (frontend_gcpad); gcadapter.c, input.c and main.c write them.
//
// Three kinds of line, each written when what it shows changes (so a session's log stays small):
//   inputlog: 12.345 s report 811 adapter port 1: 14 01 02 80 80 80 80 1e 20 | wired, rumble power | [A Z] L 0 R 0 | stick 0 0 C 0 0
//       an adapter report's nine bytes for the port (status, the two button bytes, stick X/Y, C-stick X/Y, L, R), as the
//       adapter sent them, then what gcpad.c made of them (the console's PADStatus: buttons, triggers and sticks above the origin);
//   inputlog: 12.350 s P1 pad 1 GC ADAPTER PORT 1, melee: device [A Z] L 0 R 0 | layout [A Z] L 0 R 0
//       a player's pad as the device gave it (before the controls layout) and as it goes on the wire (after it);
//   inputlog: match tick 812 P1 melee: game [A Z] L 0 R 0 stick 0 0
//       what the fighter's game read that tick (its GameModule.input_from_pad's InputRaw buttons and triggers).
#pragma once
#include <stddef.h>

#include "gcpad.h"

// The PadFrame buttons by name ("A Z L", "-" for none). Returns the length written.
size_t inputlog_pad_buttons(u16 b, char *out, size_t n);
// A game's InputRaw buttons (SM_BTN_*) by name. Returns the length written.
size_t inputlog_game_buttons(u32 b, char *out, size_t n);
// An adapter port's nine report bytes and their status (gcpad_status against the port's origin), as one line's text.
size_t inputlog_adapter_port(const u8 c[9], const GcStatus *st, char *out, size_t n);
// A pad's buttons and triggers ("[A Z] L 0 R 255").
size_t inputlog_pad(const PadFrame *f, char *out, size_t n);

// Whether an adapter port's bytes are worth a new line against the last one written: the status or a button byte changed, a
// trigger byte moved by INPUTLOG_TRIGGER_STEP or more, a stick byte by INPUTLOG_STICK_STEP.
#define INPUTLOG_TRIGGER_STEP 8
#define INPUTLOG_STICK_STEP 24
bool inputlog_adapter_due(const u8 last[9], const u8 now[9]);
// Whether a pad is worth a new line against the last one written: its buttons changed, or a trigger moved by INPUTLOG_TRIGGER_STEP
// or more or went back to 0 (sticks are left to the adapter's lines).
bool inputlog_pad_due(const PadFrame *last, const PadFrame *now);
