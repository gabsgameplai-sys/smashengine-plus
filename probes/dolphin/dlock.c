// dlock.c — the Dolphin probes' end of the tick lock (see dlock.h).
#include "dlock.h"

#include <stdio.h>
#include <string.h>

#include "dprobe.h"
#include "padlock.h"

static PlLock s_lock;
static int s_open;
static FILE *s_log;
static int s_was_live = 1;   // (the router answered on the last tick)

int dlock_open(int port, const char *log)
{
    if (!pllock_open(&s_lock, PL_ROLE_EMU, (uint16_t)port)) {
        probe_log("tick lock: no socket for the router's client port %d", port);
        return 1;
    }
    s_open = 1;
    if (log && !(s_log = fopen(log, "w"))) probe_log("tick lock: cannot write %s", log);
    probe_log("tick lock: pads of each match tick from the router (127.0.0.1:%d)", port);
    return 0;
}

int dlock_enabled(void) { return s_open; }

void dlock_close(void)
{
    if (!s_open) return;
    PlLock *l = &s_lock;
    probe_log("tick lock: %llu ticks (%llu fixed here, %llu followed, %llu stale, %llu without the router); rtt avg %.0f us max %.0f us; "
              "follower age avg %.2f ms max %.2f ms",
              (unsigned long long)l->n_ok, (unsigned long long)l->n_first, (unsigned long long)l->n_follow, (unsigned long long)l->n_stale,
              (unsigned long long)l->n_live, l->n_ok ? (double)l->rtt_sum_ns / (double)l->n_ok * 1e-3 : 0.0, (double)l->rtt_max_ns * 1e-3,
              l->n_follow ? (double)l->age_sum_us / (double)l->n_follow * 1e-3 : 0.0, (double)l->age_max_us * 1e-3);
    pllock_close(l);
    s_open = 0;
    if (s_log) fclose(s_log);
    s_log = NULL;
}

int dlock_tick(long tick, PlPad pads[PL_PORTS])
{
    if (!s_open) return DLOCK_OFF;
    if (tick == 0) pllock_new_match(&s_lock);
    PlTickRow row;
    memset(&row, 0, sizeof row);
    PlLockStatus st = pllock_get(&s_lock, (uint32_t)tick, 0, &row);
    if ((st == PLL_OK) != s_was_live) {
        s_was_live = st == PLL_OK;
        probe_log("tick lock: tick %ld: %s", tick, s_was_live ? "the router answers again" : "the router is silent: neutral pads until it answers");
    }
    if (s_log) pllock_log_row(s_log, &s_lock, tick, st, &row);
    if (st != PLL_OK) return DLOCK_NEUTRAL;
    memcpy(pads, row.pad, sizeof row.pad);
    return DLOCK_ROW;
}
