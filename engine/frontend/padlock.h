// padlock.h — the tick-lock client: asks tools/padrouter for the pads of match tick k (padlink.h "SMPT" / "SMPK";
// docs/PLAYTEST.md §10). Our app (prclient.c) and the emulator probes (probes/dolphin/dlock.c, probes/n64) share it,
// so both sides speak to the router the same way. POSIX sockets, one connected UDP socket to 127.0.0.1, no threads.
//
// A side calls pllock_new_match() when a match begins (its epoch counts up from 1) and then, at the moment its game
// takes a pad for tick k, pllock_try() (the app, once per frame until it stops saying WAIT) or pllock_get() (a probe,
// which may block the emulator thread: the router holds the faster side for the slower, and the match's first tick
// until the other side arrives). The answer is the pads of that tick: the router fixed them when the first side asked.
// A router that goes silent (PL_LOCK_DEAD_NS) turns the answer into LIVE: the caller plays on what it reads live (or
// neutral), and the client tries again every PLL_RETRY_NS with a short wait, so a router that comes back is used again.
#pragma once
#include <stdio.h>

#include "padlink.h"

#define PLL_RETRY_NS 2000000000ull       // after losing the router: ask again this often
#define PLL_PROBE_NS 150000000ull        // ...and give up on such a try after this long
#define PLL_RESEND_NS 250000000ull       // an unanswered request is sent again after this long of silence
#define PLL_START_WAIT_NS 90000000000ull // pllock_get at a match's tick 0: the other side may still be loading
#define PLL_WAIT_NS 3000000000ull        // pllock_get at any other tick: the router's holds are 0.3 s at most

typedef enum PlLockStatus {
    PLL_OK,     // `out` holds the tick's row
    PLL_WAIT,   // pllock_try: the router holds this tick (the other side is behind); call again next frame
    PLL_LIVE,   // no router (or the lock is off): use live input
} PlLockStatus;

typedef struct PlLock {
    int fd;                 // -1: closed
    u8 role;                // PL_ROLE_ENGINE | PL_ROLE_EMU
    u32 id, epoch, seq;
    bool pending;
    u32 p_tick;
    u64 p_sent_ns, heard_ns;
    bool dead, probing;
    u64 retry_ns;
    // the last row served and how it went (for the caller's log)
    u64 rtt_ns;             // request sent -> row in hand
    // totals
    u64 n_ok, n_first, n_follow, n_stale, n_live, n_wait_polls;
    u64 rtt_sum_ns, rtt_max_ns, age_sum_us, age_max_us;
} PlLock;

// Open a client of the router's client port on 127.0.0.1 (0: PL_CLIENT_PORT). False if no socket.
bool pllock_open(PlLock *l, u8 role, u16 port);
// Tell the router this side leaves the lock (so it stops holding the other side), and close.
void pllock_close(PlLock *l);
// A match begins: its ticks are a new epoch.
void pllock_new_match(PlLock *l);
// Non-blocking: send the request for `tick` once, read what has come. PLL_WAIT until the row arrives.
PlLockStatus pllock_try(PlLock *l, u32 tick, PlTickRow *out);
// Blocking: pllock_try until it is not WAIT, for at most `max_wait_ns` (0: the defaults above).
PlLockStatus pllock_get(PlLock *l, u32 tick, u64 max_wait_ns, PlTickRow *out);
u64 pllock_now_ns(void);   // CLOCK_MONOTONIC
// One line for a log (the tests compare the sides' lines with the router's table): the monotonic time, the tick, the
// epoch, how it was served (FIRST: fixed by this request, FOLLOW: the other side fixed it, STALE: live pads because
// the row was too old, LIVE: no router), the round trip and the row's age in microseconds, then the four ports.
void pllock_log_row(FILE *f, const PlLock *l, u32 tick, PlLockStatus st, const PlTickRow *row);
