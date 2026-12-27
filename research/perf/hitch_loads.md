# Loads and compiles on the main thread in a match (OPT1223 HITCH-LOADS, 2026-12-24)

The player's PC logs (an Ultimate match to its victory screen) had frames of 0.4 to 4 s in the match and on the victory screen,
some named "shader compile", some "sim" or "audio". The player asked for logging that catches these better.

## The hang watcher

`engine/frontend/app/hangwatch.c`: a thread wakes every 10 ms; once a frame has run past 100 ms (`SM_HANGWATCH_MS`; `SM_HANGWATCH=0`
off) it samples the main thread's stack every 10 ms until the frame ends, then logs the frame (tick, phase) and its most frequent
stacks: `hang: frame of N ms at tick T [where]: S samples, K stacks`, then `hang:   Nx: frame <- frame ...`. The innermost three
frames are shown as they are (the system call, the driver), then the app's own frames only (`...` for a run of library frames).
macOS: the thread suspended, its frame-pointer chain walked, names from dladdr. Windows x64: suspended just long enough to copy its
registers and its stack's top 512 KB, then unwound from the copy with RtlVirtualUnwind (the exe's .pdata); frames print as
`module+offset`, and `tools/dev/hangsym.py LOG EXE --nm llvm-nm --module smashengine.exe` names them from the exe's symbol
table (the Release build keeps it). Linux: not sampled (the stutter log only).

## What the frames were

PC (i5-9600K, Vega 48, Vulkan, the games on a USB disk), the same match each run: `--quick` Mario against Zero Suit Samus, one
stock, `--demo-sd` (Mario runs off the edge), to the victory screen. "Cold": a copy of the player's Ultimate cache without its
extracted sounds, streams and system sounds, and no `gpu` folder (shaders); "warm": the same cache's second run. Before: the
release commit 796edc1d0 built with the dev tools (for `--demo-sd`); after: this branch.

| what | where | before | fixed by |
|---|---|---|---|
| the narrator's name call: its bank read and extracted in the step (spawn_narrate -> bank_need -> ult_fs_read -> ultx) | victory screen | 1112 ms (PC cold), 471 ms (Mac) | name banks read at the build, fetched at LOADING; play-time reads from the cache only |
| the winner's jingle and the results theme (play_song -> ult_fs_fetch -> ultx) | victory screen | 367, 361 ms (PC cold), 170, 160 ms (Mac) | the results songs fetched at LOADING (AuSetup.songs_ahead) |
| effect models imported in the step on first use (emodel_find -> ult_effmodel_load -> ult_model_import) | victory screen, match | 723, 696 ms (PC cold), 160-170 ms (Mac) | loaded on the importer at the build; LOADING waits |
| the bloom's programs compiled at the first match frame (postfx q_init -> cg_compile) | match | 520 ms (Mac cold Metal cache); with mesh misses the PC's 4.1 s first frame | built on the shader workers from the app's start |
| a fighter's swing parameters read at its first draw (ult_swing_desc_load -> read_prc -> ultx) | match | 480-500 ms twice (PC cold) | fetched ahead with the motions |
| a motion's animation at its first draw (ult_motion_usable -> ult_fighter_motion_warm -> ultx) | match | 350 ms (PC cold and warm: articles' motions) | every motion's file fetched ahead on a thread |

The PC's numbers (frames over 100 ms counted from `SM_STUTTER_CSV`, LOADING left out):

| run | worst frame, match + victory screen | frames over 100 ms | of them on the victory screen | worst on the victory screen |
|---|---|---|---|---|
| before, cold | 1112 ms (victory screen: narrator name) | 12 | 7 | 1112 ms |
| before, warm | 840 ms (results handoff: dayhit_plan) | 2 | 0 | 87 ms |
| after, cold | 860 ms (results handoff: dayhit_plan) | 7 | 0 | 48 ms |
| after, warm | 861 ms (results handoff: dayhit_plan) | 1 | 0 | 84 ms |

Main-thread shader compiles or pipeline builds left in a match or on the victory screen: none in the after runs' hang reports
(no sample in gfx_shader_compile, cg_compile or a pipeline build). The `shader compile (N programs) X ms` note of the stutter log
sums the workers' compile time that finished during the frame, not the main thread's: it is not a main-thread compile.

## Not fixed

- **dayhit_plan at the results handoff** (790-860 ms on the PC, 360-400 ms on the Mac, every run): results_handoff -> dayhit_plan ->
  roll -> sim_step_pads, the day hit's plan simulating ahead on the main thread in one frame. Sim compute, not a load; it is now
  the worst frame of every run. What it would take: run the plan's rolls on a thread on a copy of the World (it is a pure function
  of the snapshot), or spread them over frames, with the results screen's first frames not needing the result.
- **The HUD's layouts at the match's first frames** (cold: 370 ms at the first match frame; warm: 240-260 ms in LOADING):
  hud_build -> ult_tag / ult_present -> lytplay_load_mem -> texture decode through the import cache and their uploads. They could
  be loaded during LOADING (lytplay's files are known from the match's fighters) and uploaded over several frames.
- **Vulkan uploads and submits**: frames of 110-180 ms in a cold match's first second are texture uploads (gfx_gpu_side_upload,
  the AMD driver) and gpu_frame_submit. Not loads; the driver's.
- **A theme's video opened at the results** (open_decoder -> d3d11): on the PC the theme's video decoder opened on the main thread
  during the results handoff frame.
- **The stutter log's own writes**: with stdout redirected to a file on the PC, a long frame's stutter lines (fprintf) took up to
  100 ms of a frame.
- **The bloom on a new PC**: its programs took 22 s on the shader workers with a cold SPIR-V cache (they queue behind the match's
  mesh programs), so a first match on a new machine opens without bloom.
- **LOADING's Ultimate effects build** (1.7 s on the player's PC: ult_vfx_create's packages) is still on the main thread, inside
  LOADING.
- **Windows: the victory extraction's index** ("victory: ultimate: the index can't be renamed into place (Permission denied):
  extracted again next run", the player's log): a rename over an existing file fails on Windows; the index is extracted again each
  run.
- **`--demo-sd` reaching the victory screen** depends on how long LOADING ran (the script's B presses keep a fixed phase against
  the session tick) and on the settings file (an empty one reached it, one the app had written didn't): with Sephiroth as P1 the match often
  never ended. Mario as P1 reached it every time.
