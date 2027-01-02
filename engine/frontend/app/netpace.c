// netpace.c — the rollback pacing log (netpace.h).
#include "netpace.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NP_WIN_MAX 1024   // frames kept for a window's percentiles (10 s at 60 fps is 600)

static struct {
    FILE *csv;
    bool tried;
    u64 t0;
    u64 win_start;   // the 10 s window (match frames only); 0 outside a match
    struct {
        u32 n;
        f32 dt[NP_WIN_MAX];
        u32 repeat, skip, slow, paused, holds, gives, stalls, rollbacks, resim_ticks, depth_max;
        f64 resim_ms_max;
        u32 wait[8], busy[8];   // per stream: frames that stalled waiting for it, and of them while it was busy
        f32 ping[8], jitter[8]; // per stream: the highest round trip and jitter seen
    } w;
    s32 me, streams;
} g;

static int cmp_f32(const void *a, const void *b)
{
    const f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y;
}

static void window_line(u64 now)
{
    if (g.w.n) {
        const u32 k = g.w.n > NP_WIN_MAX ? NP_WIN_MAX : g.w.n;
        qsort(g.w.dt, k, sizeof g.w.dt[0], cmp_f32);
        SDL_Log("netpace: %.1f s, %u frames: interval p50 %.1f p95 %.1f p99 %.1f max %.1f ms; on-time frames repeating a tick %u, "
                "skipping one %u; slow frames %u, paused %u; holds %u, ticks given back %u, stalls %u; rollbacks %u (%u ticks, deepest %u), resim max %.2f ms",
                (double)(now - g.win_start) * 1e-9, (unsigned)g.w.n, (double)g.w.dt[k / 2], (double)g.w.dt[k * 95 / 100],
                (double)g.w.dt[k * 99 / 100], (double)g.w.dt[k - 1], (unsigned)g.w.repeat, (unsigned)g.w.skip, (unsigned)g.w.slow, (unsigned)g.w.paused,
                (unsigned)g.w.holds, (unsigned)g.w.gives, (unsigned)g.w.stalls, (unsigned)g.w.rollbacks, (unsigned)g.w.resim_ticks, (unsigned)g.w.depth_max,
                g.w.resim_ms_max);
        char per[320];
        size_t pl = 0;
        per[0] = 0;
        for (s32 p = 0; p < g.streams && p < 8; p++) {
            if (p == g.me || pl + 64 >= sizeof per) continue;
            pl += (size_t)snprintf(per + pl, sizeof per - pl, "%sP%d waited on %u (busy %u), ping %.0f jitter %.0f ms", pl ? "; " : "", (int)p + 1,
                                   (unsigned)g.w.wait[p], (unsigned)g.w.busy[p], (double)g.w.ping[p], (double)g.w.jitter[p]);
        }
        if (pl) SDL_Log("netpace:   peers: %s", per);
    }
    memset(&g.w, 0, sizeof g.w);
    g.win_start = now;
}

void netpace_frame(const NetPaceFrame *f)
{
    if (!g.tried) {
        g.tried = true;
        g.t0 = f->now_ns;
        const char *p = SDL_getenv("SM_NETPACE_CSV");
        if (p && p[0] && (g.csv = fopen(p, "w")) != NULL)
            fputs("t_ms,dt_ms,where,tick,confirmed,calls,adv,held,stalled,rollbacks,resim_ticks,depth_max,resim_ms,step_ms,"
                  "ticks_ms,render_ms,swap_ms,ahead,acc,delay,gives,stall_who,stall_busy\n",
                  g.csv);
    }
    if (g.csv)
        fprintf(g.csv, "%.3f,%.3f,%s,%llu,%llu,%d,%d,%d,%d,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%u,%u\n",
                (double)(f->now_ns - g.t0) * 1e-6, (double)f->dt_ns * 1e-6, f->where, (unsigned long long)f->tick,
                (unsigned long long)f->confirmed, f->calls, f->adv, f->held, f->stalled, (unsigned)f->rollbacks,
                (unsigned)f->resim_ticks, (unsigned)f->depth_max, (double)f->resim_ns * 1e-6, (double)f->step_ns * 1e-6,
                (double)f->ticks_ns * 1e-6, (double)f->render_ns * 1e-6, (double)f->swap_ns * 1e-6, (double)f->ahead,
                (double)f->acc, (int)f->delay, (int)f->gives, (unsigned)f->stall_who, (unsigned)f->stall_busy);
    if (strcmp(f->where, "match") != 0) {
        g.win_start = 0;
        return;
    }
    if (!g.win_start) {
        memset(&g.w, 0, sizeof g.w);
        g.win_start = f->now_ns;
        return;   // (the first match frame's interval spans the load)
    }
    const f32 dt = (f32)((f64)f->dt_ns * 1e-6);
    if (g.w.n < NP_WIN_MAX) g.w.dt[g.w.n] = dt;
    g.w.n++;
    // on time: within a quarter of a tick of a whole number k of ticks (k 1-3: 60, 30, 20 fps); it should show exactly k new ticks
    const s32 k = (s32)(dt / 16.6667F + 0.5F);
    const f32 off = dt - (f32)k * 16.6667F;
    const bool paused = f->calls > f->adv + f->held + f->stalled;   // (the room's gap pause and countdown: not judder)
    if (paused) g.w.paused++;
    else if (k >= 1 && k <= 3 && off > -4.17F && off < 4.17F) {
        if (f->adv < k) g.w.repeat++;
        else if (f->adv > k) g.w.skip++;
    }
    if (dt >= 20.8F) g.w.slow++;
    g.w.holds += (u32)f->held, g.w.gives += (u32)f->gives, g.w.stalls += (u32)f->stalled;
    g.w.rollbacks += f->rollbacks, g.w.resim_ticks += f->resim_ticks;
    if (f->depth_max > g.w.depth_max) g.w.depth_max = f->depth_max;
    g.me = f->me, g.streams = f->streams;
    for (s32 p = 0; p < f->streams && p < 8; p++) {
        if ((f->stall_who >> p) & 1u) g.w.wait[p]++;
        if ((f->stall_busy >> p) & 1u) g.w.busy[p]++;
        if (f->ping_ms && f->ping_ms[p] > g.w.ping[p]) g.w.ping[p] = f->ping_ms[p];
        if (f->jitter_ms && f->jitter_ms[p] > g.w.jitter[p]) g.w.jitter[p] = f->jitter_ms[p];
    }
    const f64 rms = (f64)f->resim_ns * 1e-6;
    if (rms > g.w.resim_ms_max) g.w.resim_ms_max = rms;
    if (f->now_ns - g.win_start >= 10000000000ull) window_line(f->now_ns);
}

void netpace_close(void)
{
    if (g.csv) fclose(g.csv), g.csv = NULL;
}
