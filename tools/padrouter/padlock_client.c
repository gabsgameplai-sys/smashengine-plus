// padlock_client — a stand-in for one side of a verify session, for tests and for measuring the tick lock
// (tools/test_ticklock.py; docs/PLAYTEST.md §10). It runs the real client (engine/frontend/padlock.c) on its own
// clock: every period it asks the router for the next match tick's pads, as a game's pad hook does, and logs the answer
// (padlock.h pllock_log_row). Nothing here is a game; the clocks, stalls and start times are the test's.
//
//   padlock_client --port N --role engine|emu [--hz 60.0] [--start-ms D] [--ticks N] [--log FILE]
//                  [--async] [--stall-tick K --stall-ms M] [--matches N]
//
//   --start-ms D   wait D ms before the match's first tick (the other side's load time)
//   --async        ask as our app does (pllock_try once per frame; a held tick is skipped and asked again next frame)
//                  instead of as a probe does (pllock_get, blocking the emulator's thread)
//   --stall-tick K --stall-ms M   a hitch: the side stops for M ms before asking for tick K
//   --matches N    N matches of --ticks ticks each, a new epoch for every one
// Exit status 0 when it got through every tick; the summary line goes to stdout.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "padlock.h"

static void sleep_until(u64 t)
{
    for (;;) {
        u64 now = pllock_now_ns();
        if (now >= t) return;
        u64 d = t - now;
        if (d > 300000ull) {   // (wake 200 us early, then spin: sub-100 us timing)
            d -= 200000ull;
            struct timespec ts = { (time_t)(d / 1000000000ull), (long)(d % 1000000000ull) };
            nanosleep(&ts, NULL);
        }
    }
}

int main(int argc, char **argv)
{
    u16 port = PL_CLIENT_PORT;
    u8 role = PL_ROLE_EMU;
    double hz = 60.0;
    long start_ms = 0, ticks = 600, stall_tick = -1, stall_ms = 0, matches = 1;
    const char *log = NULL;
    bool async = false;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--port") && v) port = (u16)atoi(v), i++;
        else if (!strcmp(a, "--role") && v) role = !strcmp(v, "engine") ? PL_ROLE_ENGINE : PL_ROLE_EMU, i++;
        else if (!strcmp(a, "--hz") && v) hz = atof(v), i++;
        else if (!strcmp(a, "--start-ms") && v) start_ms = atol(v), i++;
        else if (!strcmp(a, "--ticks") && v) ticks = atol(v), i++;
        else if (!strcmp(a, "--log") && v) log = v, i++;
        else if (!strcmp(a, "--async")) async = true;
        else if (!strcmp(a, "--stall-tick") && v) stall_tick = atol(v), i++;
        else if (!strcmp(a, "--stall-ms") && v) stall_ms = atol(v), i++;
        else if (!strcmp(a, "--matches") && v) matches = atol(v), i++;
        else {
            fprintf(stderr, "padlock_client: unknown option %s\n", a);
            return 2;
        }
    }
    PlLock lk;
    if (!pllock_open(&lk, role, port)) {
        fprintf(stderr, "padlock_client: no socket\n");
        return 2;
    }
    FILE *f = log ? fopen(log, "w") : NULL;
    u64 period = (u64)(1e9 / hz);
    sleep_until(pllock_now_ns() + (u64)start_ms * 1000000ull);
    long skipped = 0, live = 0, done = 0;
    for (long m = 0; m < matches; m++) {
        pllock_new_match(&lk);
        u64 next = pllock_now_ns();
        for (long k = 0; k < ticks; k++) {
            if (k == stall_tick && stall_ms) {
                sleep_until(pllock_now_ns() + (u64)stall_ms * 1000000ull);
                next = pllock_now_ns();
            }
            sleep_until(next);
            next += period;
            PlTickRow row;
            memset(&row, 0, sizeof row);
            PlLockStatus st;
            if (async) {   // our app: once per frame; a held tick waits for the next frame
                u64 t0 = pllock_now_ns();
                do {   // (as prclient.c: up to 1.5 ms for the answer before the frame is skipped)
                    st = pllock_try(&lk, (u32)k, &row);
                    if (st != PLL_WAIT) break;
                    struct timespec ts = { 0, 50000 };
                    nanosleep(&ts, NULL);
                } while (pllock_now_ns() - t0 < 1500000ull);
                if (st == PLL_WAIT) {
                    skipped++;
                    k--;
                    continue;
                }
            } else {
                st = pllock_get(&lk, (u32)k, 0, &row);
            }
            // (an emulator's frame limiter: held a frame or more behind its schedule, it starts again from now, not in a burst)
            u64 now = pllock_now_ns();
            if (now > next + period) next = now + period;
            if (st == PLL_LIVE) live++;
            if (f) pllock_log_row(f, &lk, (u32)k, st, &row);
            done++;
        }
    }
    printf("padlock_client %s: %ld ticks, %ld frames skipped, %ld without the router; %llu fixed here, %llu followed, %llu stale; rtt avg %.0f us "
           "max %.0f us; follower age avg %.2f ms max %.2f ms\n", role == PL_ROLE_ENGINE ? "engine" : "emu", done, skipped, live,
           (unsigned long long)lk.n_first, (unsigned long long)lk.n_follow, (unsigned long long)lk.n_stale,
           lk.n_ok ? (double)lk.rtt_sum_ns / (double)lk.n_ok * 1e-3 : 0.0, (double)lk.rtt_max_ns * 1e-3,
           lk.n_follow ? (double)lk.age_sum_us / (double)lk.n_follow * 1e-3 : 0.0, (double)lk.age_max_us * 1e-3);
    pllock_close(&lk);
    if (f) fclose(f);
    return 0;
}
