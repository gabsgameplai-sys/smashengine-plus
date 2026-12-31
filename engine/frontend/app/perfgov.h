// perfgov.h — the quality tier and the governor (research/perf/auto_settings.md, FRONTEND §3.9 "Quality").
//
// Presentation only. Nothing here enters the Session: the sim, its tick rate, the replays, netplay and the checksums never depend on
// it. It picks how the frame is drawn (the 3D scene's resolution, the shadows, the bloom) and how much the select screen makes ahead.
//
//   tier      LOW / MEDIUM / HIGH, from a short silent probe at the first launch (and again when the renderer string changes: a new
//             GPU or driver): perfgl_probe's fill and submission timings, measured, not the device's name. The SDL_GPU backend has
//             no probe: HIGH (its frames are watched like any).
//   ladder    PERF_LEVELS levels, 0 the best; each a step cheaper, in the order the low-end laptop's profile says they pay
//             (research/perf/lowend_linux.md): the shadow map's size, then the scene's resolution, the shadows and bloom off, a
//             lower resolution again. A tier starts every game at its level (HIGH 0, MEDIUM 2, LOW 4).
//   governor  in a live match, the frame's cost (the larger of its main-thread work and its GPU time: perfgl.h) against the
//             tick's 16.7 ms. Down one level when the 90th percentile of 1.5 s runs over it; up one when the level above is
//             predicted (its measured cost if it was played, else a fixed ratio) to fit under 80% with room, either at the next
//             match's start or after 10 s of headroom. Changes wait for a safe frame (no hitlag, no close-up). A level stepped
//             down from isn't tried again for two matches. The level is learned per game and saved.
//   frame rate below the ladder (research/perf/render_decouple.md): the game runs 60 ticks a second whatever the frame rate (main.c
//             counts the display's refreshes and ticks once a refresh), so a frame that can't hold 60 is drawn every 2nd tick (30 fps)
//             and then every 3rd (20 fps): `frame_div`, the ticks a drawn frame. It steps down when the ladder has no level left and
//             the frame still runs over the budget of its ticks (the GPU's 75th percentile), or at once when the main thread sets the
//             pace (its median over the budget: the ladder's knobs are GPU work); it steps back up first, before any level does,
//             when the frame's 95th percentile fits 80% of one tick fewer. Learned per game like the level.
//   pins      every knob can be pinned in the settings (LocalSettings.q_*): a pinned knob is never changed, and levels that
//             differ only in pinned knobs are skipped. quality LOW / MEDIUM / HIGH fixes the tier's level (no governor).
// Overrides for tests: $SM_PERF_TIER=low|medium|high (the tier, no probe), $SM_PERF_LEVEL=N (a fixed level, no governor),
// $SM_PERF_LOG=1 (a line a second while a match is live), $SM_PERF_DIV=N (a fixed frame_div, 1..3).
#pragma once
#include "settings.h"
#include "sm_types.h"

typedef enum PerfTier { PERF_TIER_LOW, PERF_TIER_MEDIUM, PERF_TIER_HIGH, PERF_TIER_COUNT } PerfTier;
extern const char *const kPerfTierNames[PERF_TIER_COUNT];   // "LOW", "MEDIUM", "HIGH"

#define PERF_LEVELS 7
enum { PERF_SHADOWS_OFF, PERF_SHADOWS_LOW, PERF_SHADOWS_HIGH };

typedef struct PerfKnobs {
    s32 scale_pct;   // the match scene's resolution, percent of the window (the gl renderer; 100 elsewhere)
    s32 shadows;     // PERF_SHADOWS_*: off, the map at half size, full
    bool bloom;      // Ultimate's bloom (postfx.h)
    bool prefetch;   // the select screen's models and pictures made ahead (models_set_budget)
    s32 frame_div;   // ticks a drawn frame (1: 60 fps, 2: 30, 3: 20): the frame rate, never the game's speed
    bool menu_lite;  // the menus' lighter path (the LOW tier's start level or below: the select screen's cssview_set_lite); never in a capture
} PerfKnobs;

// One drawn frame, as the governor sees it.
typedef struct PerfFrame {
    s32 game;         // the match's stage game (MGAME_*), or -1: not a live match frame (menus, loading, paused, results)
    bool safe;        // a change now won't pop in the middle of a hit (no hitlag on the last ticks, no close-up)
    f32 cpu_ms;       // the frame's main-thread work, from the frame's start to its submit (no swap wait)
    f32 gpu_ms;       // perfgl_gpu_ms (< 0: unknown, the SDL_GPU backend)
    f32 interval_ms;  // since the last frame began
} PerfFrame;

// At start-up, once the renderer exists: probe if the settings have no tier or another renderer's (true: the settings changed and
// want saving). is_gl: the gl backend (the probe and the scaled scene are gl's). capture: a run that saves pictures (--screenshot,
// --shot-at: tests and reference captures): drawn at level 0, no probe, no governor, unless $SM_PERF_TIER / $SM_PERF_LEVEL say otherwise.
bool perfgov_init(LocalSettings *s, bool is_gl, bool capture);
// After the settings were replaced (the settings page's reset to defaults): re-read the governor's per-run state so the next
// match starts from the settings, not from what the old ones left behind -- the futility mask and, if a match is live, its
// learned level and divider.
void perfgov_resync(const LocalSettings *s);
// Every drawn frame, after its submit. True when the settings changed (a learned level) and want saving.
bool perfgov_frame(LocalSettings *s, const PerfFrame *f);
// The knobs to draw with for `game` (MGAME_*; -1 the menus: the tier's start level), the pins applied.
PerfKnobs perfgov_knobs(const LocalSettings *s, s32 game);
// The tier in use (the quality setting's, else the probe's).
PerfTier perfgov_tier(const LocalSettings *s);
// The level in use for `game` (-1: the menus' level).
s32 perfgov_level(const LocalSettings *s, s32 game);
// The governor's level changes since launch (for the logs and the benchmarks).
u32 perfgov_changes(void);
// Is this frame's 3D scene drawn scaled (knobs.scale_pct < 100 on gl)? The scaled size of w x h.
bool perfgov_scaled(const PerfKnobs *k, u32 w, u32 h, u32 *sw, u32 *sh);
