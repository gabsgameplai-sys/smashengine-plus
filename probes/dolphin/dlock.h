// dlock.h — the Dolphin probes' end of the tick lock (docs/PLAYTEST.md §10; engine/frontend/padlock.h).
//
// In a verify session (--lock-router PORT, tools/emu_match.py --padrouter) the Melee and Brawl probes do not leave the
// pads to Dolphin's DSU client in a match: at the game's own pad hook (the one trace mode injects at) they ask
// tools/padrouter for the pads of the match tick and write the answer into the game, so our app and the game consume
// the same pad for the same tick. A router that goes silent (1 s) turns the answer into a neutral pad, as our app's
// does, and the probe asks again every 2 s.
#pragma once
#include <stdint.h>

#include "padlink.h"

enum { DLOCK_OFF = 0,    // not enabled: leave the pads to the controllers
       DLOCK_ROW,        // pads[] holds the tick's pads (the engine/emulator side's)
       DLOCK_NEUTRAL };  // the router is silent: write a neutral pad

// Subscribe on 127.0.0.1:port as the emulator side; `log` (or NULL) gets a line per tick. 0 on success.
int dlock_open(int port, const char *log);
void dlock_close(void);   // leaves the lock, prints the totals
int dlock_enabled(void);
// The pads of match tick `tick` (tick 0 begins a new epoch). May wait: for the other side at tick 0 (a few seconds
// while our app loads) and while the router holds the faster side (a few ms).
int dlock_tick(long tick, PlPad pads[PL_PORTS]);
