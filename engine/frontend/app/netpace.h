// netpace.h — the rollback pacing log: what each drawn frame of a room did, so an uneven match says why
// (research/perf/rollback_pacing.md).
//
// Per drawn frame the app hands over the frame's interval, how many ticks it ran and how they went (advanced, held by the
// time sync, stalled on a peer's input), the rollbacks and their resimulated ticks and time, and the draw and swap times.
// Two outputs:
//   - $SM_NETPACE_CSV=path: every frame of the room, one row each (tools/dev/netpace.py summarises them).
//   - A `netpace:` line in the log every 10 s of a match: the frame-time percentiles, the frames that showed a repeated or a
//     skipped tick though they were on time (judder), the holds and stalls, and the rollbacks' depth and resim time; then per
//     peer the frames that stalled waiting for it (and of them those while it said it was in a long frame: its hitch, not
//     the network) and its round trip and jitter at their highest in the window.
// Presentation only: nothing here reaches the session.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

typedef struct NetPaceFrame {
    u64 now_ns, dt_ns;     // the frame's start, and its interval from the last frame's start
    const char *where;     // "match", "css", "loading", ...
    u64 tick, confirmed;   // the session's tick after the frame's ticks, and the newest confirmed
    s32 calls;             // tick() calls this frame
    s32 adv, held, stalled; // of them: advanced, held by the time sync, stalled on a peer's input
    u32 rollbacks, resim_ticks, depth_max;
    u64 resim_ns, step_ns; // the sim's time resimulating, and simulating the new ticks
    u64 ticks_ns, render_ns, swap_ns;
    f32 ahead;             // the time sync's frames ahead of the slowest peer
    f32 acc;               // the accumulator's fraction of a tick left after the frame (the drawn tick's phase)
    s32 delay;             // the room's input delay
    s32 gives;             // time sync corrections started this frame (a tick given back: the app's net_pace)
    u8 stall_who, stall_busy; // the streams a stall waited for, and those of them in a long frame of their own (NetplayPace)
    s32 me, streams;       // this machine's stream and the room's count (the per-peer parts of the log line)
    const f32 *ping_ms, *jitter_ms;   // per stream (NetplayStats), or NULL
} NetPaceFrame;

void netpace_frame(const NetPaceFrame *f);
void netpace_close(void);
