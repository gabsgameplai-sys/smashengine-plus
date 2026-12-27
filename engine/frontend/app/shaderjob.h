// shaderjob.h — the shader job: every game's model-pass programs built ahead, in the background, on this machine (docs/sdl_gpu_port.md
// "The shader job"; research/perf/shader_bg.md; FRONTEND.md "The GAMES screen's preparing lines").
//
// Its input is each game's program set (progset.h: the "scan" portraitbake --progset made from the game's files, and the "run" records
// this app's uploads met besides). Its output is the drivers' and our caches holding every program, so a match finds them built:
// SPIR-V in the import cache everywhere; Metal's and the Vulkan / D3D12 drivers' own shader and pipeline caches (the pipelines are made
// and released: mesh_programs_warm); DXBC in the import cache on D3D12 (gfx_shader.c); GL program binaries in the import cache, linked
// on glcompile's thread. What was built is remembered by record (game "gpu", kind "shaderjob", one entry per mesh_programs_identity():
// the shader code, the chain's versions and the driver), so after an app or driver update the job runs again by itself.
//
// Order: the records no game claimed (effects, items, HUD models a match met), then every game's default costumes, the competitive
// stages, the other costumes, the other stages; a fighter the select screen rests on goes first (shaderjob_hover). Never on the main
// thread (its frame call only polls and queues), on low-priority workers (gfx_work_submit_low; GL: glcompile's queue behind a match's),
// paused while a match loads or runs. Presentation only: no sim, no netplay content.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

// After mesh_init: installs the upload observer, reads the sets and what was built. passive: a scripted screenshot's (the progress is
// read for the GAMES page, nothing is built or written).
void shaderjob_init(bool passive);
void shaderjob_shutdown(void);
// Once a frame (main thread). busy: a match loads or runs (nothing new is queued then).
void shaderjob_frame(bool busy);
// The select screen's cursor rests on this fighter: its costumes' programs go first.
void shaderjob_hover(s32 game, s32 kind, s32 costume);
// A game's scan entry was (re)written (the bake job's scan step): read it again.
void shaderjob_reload(s32 game);

typedef struct ShaderJobProgress {
    u32 total, done;     // programs (one per material key) in the game's set, built on this machine
    bool scanned;        // the scan entry is there (else only what this app met)
    bool active;         // building now
    bool off;            // this machine can't build ahead (GL with no compile thread, SM_SHADER_JOB=0)
    f64 eta_s;           // seconds to go at the current rate (< 0 unknown)
} ShaderJobProgress;
void shaderjob_progress(s32 game, ShaderJobProgress *out);
