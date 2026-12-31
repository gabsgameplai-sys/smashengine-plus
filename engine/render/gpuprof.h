// gpuprof.h — the frame's GPU time per pass and draw category, and the CPU's per phase (SM_GPU_PROF=1).
//
// Off unless $SM_GPU_PROF is set: then every frame's work is cut into sections (gpuprof_section switches
// the current one; time is charged to whichever section is current), each section a GL_TIME_ELAPSED
// query. The queries ride a ring of frames and are read back GPUPROF_RING frames later, so reading
// them never waits on the GPU. gpuprof_report logs the averages since the last report. The browser
// build has no timer queries: there it times the CPU side only.
//
// On macOS a query boundary ends the driver's Metal command buffer (and splits the render pass), and with
// vsync on the next one can wait for a free buffer: the sections' sum runs above the unprofiled frame, and
// a live (vsync-paced) run is distorted. Compare sections in a --bench-frames run (vsync off); for live runs
// SM_GPU_PROF=cpu keeps the CPU side only (each section's main-thread time, the long frames' breakdown).
#pragma once

#include <stddef.h>

#include "sm_types.h"

typedef enum GpSection {
    GP_NONE = -1,
    GP_CLEAR,          // the frame's clear and the stage's background colour
    GP_STAGE_BG,       // a stage's far background / wallpaper / layers drawn without depth
    GP_STAGE,          // the stage's models
    GP_OFFSCREEN,      // render targets (Melee's reflection, the select screen's portraits, model textures)
    GP_SHADOWS,        // the fighters' shadows (SSB64's quads, the other games' shadow-map pass)
    GP_FIGHTERS_SSB64,
    GP_FIGHTERS_MELEE, // (and Melee's items)
    GP_FIGHTERS_BRAWL,
    GP_FIGHTERS_SM4SH,
    GP_FIGHTERS_ULT,
    GP_STAGE_FG,       // a stage's layers over the fighters
    GP_EFFECTS,
    GP_DEBUG,          // the debug renderer (shapes, articles)
    GP_UI,             // the session's draw list, the select screen
    GP_HUD,
    GP_SHELL,          // the shell overlay, themes' video
    GP_IMGUI,
    GP_ASSETS,         // the frame's asset work: the importer's deliveries, model uploads
    GP_SHELL_BG,       // the shell's own backdrop with no session (theme_backdrop: the main menu, games, settings)
    GP_CSS_BG,         // the select screen's backdrop (a game's themebd, the flames, a shader/image/video background) and its captures
    GP_CSS_GRID,       // its grid: the backing, the windows, the roster's region, the cells and their portraits
    GP_CSS_PANELS,     // the players' tokens, panels (boxes, fighters, names), the Random button, the rules bar
    GP_CSS_CURSORS,    // the cursors
    GP_CSS_POST,       // the stencils (appear / reveal) and the canvas's blit to the screen
    GP_TEXT,           // the select screen's text batches (dr_flush's), wherever they are flushed
    GP_N
} GpSection;

// CPU phases (gpuprof_cpu_add): what the main thread spends where.
typedef enum GpCpu { GPC_TICK, GPC_RENDER, GPC_SWAP, GPC_FRAME, GPC_N } GpCpu;

bool gpuprof_on(void);
void gpuprof_frame_begin(void);
// Switch the current section; returns the previous one (to restore after a nested category).
GpSection gpuprof_section(GpSection s);
void gpuprof_frame_end(void);
void gpuprof_cpu_add(GpCpu c, u64 ns);
// Log the averages since the last report (label: the game, the bench) and start over.
void gpuprof_report(const char *label);
// The last frame's main-thread time per section (ms, its CPU side: the calls, not the GPU's work), as text.
void gpuprof_last_cpu(char *out, size_t n);
// Frames recorded since the last report.
u32 gpuprof_frames(void);
