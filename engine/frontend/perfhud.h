// perfhud.h — the performance overlay (FRONTEND §5.20 "Developer tools"): the frame rate, the frames over the pacing target,
// and a heatmap of where each of the last frames' main-thread time went, drawn small in a corner over every screen.
//
// For chasing stutter on a player's machine: $SM_PERF_HUD=1 turns it on from launch (a join script's line), Shift+F11 cycles it
// (full, the text lines only, off) and Ctrl+F11 zeroes its counters; both keys are developer keys (devkeys.h), and also act in any
// run started with $SM_PERF_HUD set.
//
// Local surface only: it reads clocks and counters the frame already has, never the Session, so the sim, the replays, netplay and
// the checksums never see it. Off, every call is one branch on a global (perfhud_add's inline test); on, a frame costs a few
// clock reads and adds, and its drawing ~700 draw-list commands: nothing is allocated after start.
//
// What a frame is: perfhud_begin is called at the top of each app frame (the same place as stutter_begin). It closes the frame
// before it: that frame's interval (begin to begin: what the player saw), the zones charged to it since its begin (perfhud_add), and
// "other" (the interval less the zones: the OS, another process, a wait this module was not told about). The zones are disjoint:
// a caller charging a part nested inside another zone's span subtracts it there (main.c's render cuts).
//
//   counts   frames over the target (the frame's pacing interval: PERFHUD_OVER_FRAC above it, so a vsync's jitter isn't one),
//            over 2x the target, over 100 ms and over 250 ms: since the HUD came on (or Ctrl+F11) and in the last 10 s
//            (ten one-second buckets).
//   heatmap  the last PERFHUD_COLS frames, one column each, one row a zone, coloured by that zone's ms in the frame; a top row
//            coloured by the frame's interval against the target; a bottom row lit while the portrait-bake child process runs.
//   lists    this frame's three largest zones, and the worst frame of the last 10 s (its interval, where, its three largest).
#pragma once
#include <stdbool.h>

#include "sm_types.h"
#include "uidl.h"

// The zones: the app's main-thread phases, in the order a frame runs them.
typedef enum PhZone {
    PH_EVENTS,     // SDL's events (the shell's and the inspector's handlers)
    PH_INPUT,      // the pads' read (input_frame)
    PH_SIM,        // the session's ticks (local: fsession_step and its copies; netplay: the forward steps)
    PH_ROLLBACK,   // netplay's re-simulated ticks
    PH_NET,        // netplay's own work in its ticks (packets, the time sync), the tick less its steps
    PH_MODELS,     // models_frame and the theme's props (asset work)
    PH_IMPORTER,   // the importer's deliveries and the select screen's prefetch
    PH_UPLOADS,    // models_pump: the models' and textures' GPU uploads
    PH_PROGRAMS,   // the rest of the asset work: shader programs, the effects' build at LOADING, the background jobs' pumps
    PH_BAKEDART,   // the baked portraits' main-thread work (cell-cache uploads and composites: bakedart.h)
    PH_WORLD,      // the render up to the UI: the match's 3D scene, the stage, the effects (the asset work not counted)
    PH_SELECT,     // the select screen's view and its flows: stencils, the appearing hexes, the stage select, the results' ground
    PH_HUD,        // the match HUD, the stage game's own HUD parts and its end sign
    PH_SHELL,      // the shell's pages over everything
    PH_UI,         // the rest of the draw: the inspector (ImGui), the capture, this overlay
    PH_SWAP,       // the swap and the GPU waits (gfx_last_submit's swap and sync, the pacing wait in it)
    PH_AUDIO,      // the audio frame (mixing top-ups, the menu music, the theme's sounds)
    PH_PACE,       // before the frame's start: the app's own limiters' waits (frame_rate_pace, --fps-cap, $SM_FRAME_HZ, --vsync-sim) and set-up
    PH_OTHER,      // the interval less everything above (computed, not charged)
    PH_COUNT
} PhZone;

extern const char *const kPhZoneNames[PH_COUNT];   // short lower-case names, <= 8 chars ("sim", "uploads", ...)

#define PERFHUD_COLS 240          // frames in the heatmap
#define PERFHUD_OVER_FRAC 0.25F   // a frame is over the target past target * (1 + this)
#define PERFHUD_WINDOW_S 10       // the "last 10 s" window, in one-second buckets

enum { PERFHUD_OFF, PERFHUD_FULL, PERFHUD_TEXT, PERFHUD_MODES };

extern bool g_perfhud_on;   // collecting (the HUD is shown, in either mode)

// At start: $SM_PERF_HUD ("1" / "full": the full HUD, "text": the text lines, "0" or unset: off) read, the counters zeroed.
void perfhud_init(const char *env);
// Whether the run was started with $SM_PERF_HUD set to anything (its keys then act without the developer keys).
bool perfhud_env_set(void);
s32 perfhud_mode(void);
void perfhud_set_mode(s32 mode);   // PERFHUD_*: turning it on starts the counters from zero
void perfhud_cycle(void);          // off -> full -> text -> off
void perfhud_reset(void);          // the counters, the window and the heatmap zeroed (Ctrl+F11)

// Charge `ns` to a zone of the current frame (added up).
static inline void perfhud_add(PhZone z, u64 ns)
{
    extern u64 g_perfhud_zone_ns[PH_COUNT];
    if (g_perfhud_on) g_perfhud_zone_ns[z] += ns;
}

// Move `ns` of the current frame from one zone to another (at most what `from` holds): netplay's steps, known after the ticks.
static inline void perfhud_move(PhZone from, PhZone to, u64 ns)
{
    extern u64 g_perfhud_zone_ns[PH_COUNT];
    if (!g_perfhud_on) return;
    if (ns > g_perfhud_zone_ns[from]) ns = g_perfhud_zone_ns[from];
    g_perfhud_zone_ns[from] -= ns, g_perfhud_zone_ns[to] += ns;
}

// A new frame starts at now_ns (monotonic). target_ns: the interval the app paces this frame to (a tick's 1/60 s times the frame
// rate's divisor, perfgov.h frame_div); where: what it shows ("match", "css"...: a string that outlives the call); baking: the
// portrait-bake child runs now. Closes the frame before it.
void perfhud_begin(u64 now_ns, u64 target_ns, const char *where, bool baking);

typedef struct PerfHudCounts { u32 frames, over, over2x, over100, over250; } PerfHudCounts;
typedef struct PerfHudStats {
    PerfHudCounts total, last10;
    f32 fps;              // smoothed (the interval's moving average)
    f32 frame_ms;         // the last closed frame's interval
    f32 target_ms;
    f32 zone_ms[PH_COUNT];        // the last closed frame's zones
    f32 worst_ms;                 // the last 10 s' worst interval (0: none), its zones and where
    f32 worst_zone_ms[PH_COUNT];
    const char *worst_where;
} PerfHudStats;
void perfhud_stats(PerfHudStats *out);

// The n largest zones of ms[PH_COUNT] (indices, largest first; zones under 0.05 ms left out): how many were written.
s32 perfhud_top(const f32 *ms, s32 *idx, s32 n);

// Draw the HUD into dl with its top-right corner at (x1, y0) of the UI space (uidl.h). Nothing when off.
void perfhud_draw(UiDrawList *dl, f32 x1, f32 y0);

// The run's summary line (the app logs it on quit): frames and counts since the HUD came on. Empty when it never was.
void perfhud_summary(char *out, size_t n);
