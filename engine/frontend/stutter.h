// stutter.h — the stutter log: why a frame hitched or the sound broke up, written to the run's log (applog.h)
// as it happens, so a playtester's report says where the time went.
//
// Always on and cheap (a few clock reads and adds a frame; nothing is allocated after init). Headless: the
// caller passes times in ns, so tests drive it with a made-up clock.
//
// What it watches, once per rendered frame (stutter_begin finalises the frame before it):
//   - The frame interval (begin to begin) against the display's refresh. A frame is a HITCH when it ran
//     longer than 1.5 refreshes (and at least 4 ms over one); SM_STUTTER_MS=N sets the threshold in ms.
//   - Judder with a steady interval: in display pacing (one tick per refresh, vdiv 1) a frame that stepped
//     no tick or two is a TICK SKIP / DOUBLE TICK; the picture jumps even though the frame was on time.
//   - The time per phase (events, input, tick, render, swap, audio, assets, shell) and the longest single
//     tick, so the line names the cause: "tick 31 ms", "swap 40 ms: the display or compositor was late",
//     "unaccounted 52 ms: outside our code (the OS, a window drag, another process, a breakpoint)".
//   - Named notes the frame ran into (stutter_note): a shader compile, an importer delivery, a model
//     upload, the menus' sounds being extracted. They ride on the hitch's line.
//   - The audio queue (push model: audio.c tops the device queue up to ~50 ms once a frame). An UNDERRUN is
//     the queue reaching 0 before the top-up; the line says how late the top-up was and how long the frame
//     before it took. A top-up whose mixing took over 2 ms is logged too (AUDIO SLOW).
// Lines go through the sink (SDL_Log in the app: the log file and the console), each starting "stutter:".
// At most 12 detail lines a second; the rest are counted into the summary every 10 s a hitch happened in
// and the run's summary at the end. A severe hitch (100 ms+) or an underrun also lists the frames before it.
//
// SM_STUTTER_CSV=path writes every frame (tick, interval, phases, ticks, flags) for plotting; SM_STUTTER=0
// switches the log off.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

typedef enum StPhase { ST_EVENTS, ST_INPUT, ST_TICK, ST_RENDER, ST_SWAP, ST_AUDIO, ST_ASSETS, ST_SHELL, ST_N } StPhase;

typedef void (*StutterSink)(const char *line);

// The sink (NULL: stderr). Call before the first frame.
void stutter_init(StutterSink sink);
// The display and the pacing this frame ran under: refresh in Hz (0 unknown), display-paced with `vdiv`
// refreshes per tick (0 when not paced: the timer's accumulator steps a variable number of ticks).
void stutter_display(f32 refresh_hz, bool display_paced, s32 vdiv);
// The frame rate this frame ran at: a tick drawn every `div` (1 / 2 / 3: 60 / 30 / 20 fps, perfgov.h). A frame is a hitch past 1.5 of
// its own interval (div refreshes), and display pacing steps `div` ticks a frame. Default 1.
void stutter_frame_div(s32 div);
// A new frame starts at `now_ns` (a monotonic clock). `where` names what the frame showed ("match", "css",
// "loading", "shell"...: a string that outlives the call), `tick` the session's tick then. Finalises the
// frame before it, which may log.
void stutter_begin(u64 now_ns, const char *where, u64 tick);
// Time spent in a phase this frame (added up).
void stutter_phase(StPhase p, u64 ns);
// The frame stepped `n` ticks, the slowest taking `max_ns`; `tick_no` is the session's tick after them.
void stutter_ticks(s32 n, u64 max_ns, u64 tick_no);
// Something the frame ran into that can take long (at most 6 a frame, kept with the hitch's line).
void stutter_note(const char *what, f64 ms);
// The audio top-up: the device queue held `queued` of `target` frames (at `rate_hz`) before it, so target - queued
// were mixed, taking `mix_ns`, at `now_ns`. An empty queue where the stream had audio is an underrun.
void stutter_audio(s32 queued, s32 target, s32 rate_hz, u64 mix_ns, u64 now_ns);
// The run's summary line(s) (the app calls it on quit).
void stutter_summary(void);

typedef struct StutterStats {
    u32 frames, hitches, tick_skips, double_ticks, underruns, slow_mixes;
    f64 worst_ms;
} StutterStats;
StutterStats stutter_stats(void);
void stutter_reset(void);   // tests: forget everything (counters, the window, the ring)
