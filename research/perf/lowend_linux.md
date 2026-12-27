# Low-end Linux: the games on a 2014 laptop

How the five games run on a low-spec Linux machine, where the time goes, and what would make them
faster, ranked (2026-12, branch LINUX-BENCH). The build and run tooling is tools/linux (README.md).

## The machine

An Artix Linux laptop from about 2014: Intel Celeron 2957U (Haswell, 2 cores, 2 threads, 1.4 GHz,
no turbo), Haswell HD Graphics (Mesa 21.3.2 i965, GL 4.5 core), 3.7 GB RAM and no swap, a 15 GB SSD with
1.3 GB free (gcc 11.1, glibc 2.33), a 1366x768 60 Hz panel. The game files are on an SD card mounted at /mnt
through FUSE (`fuseblk`), because the internal disk can't hold them, and so is the import cache
(`/mnt/smashengine_cache_linux`: 37 MB after the matches, 278 MB after the character select sweeps too). The app draws with GL: SDL_GPU isn't built
(no glslang / SPIR-V there), which is the fallback path the Mac never takes by default.

Runs: `tools/linux/run.sh` through a `bench.sh` on the laptop (the card's images, the card's cache, a scratch
settings file, `$SM_STUTTER_CSV`), a 1280x720 window on the laptop's display, dummy audio, CPU players at level 9,
`--quit-at 4200` session ticks (about 70 s of match). `tools/linux/benchsum.py` summarises a run's stutter CSV
and run.sh's samples; the first 120 match frames are left out. Mario and Fox for 1v1 on Final Destination
(SSB64: its default stage), Mario, Fox, Link and Samus for 4-player on Battlefield.

## Building on current release

`tools/linux/build.sh cmake sync sdl3 engine package` failed on release at 584c0cc83. Built with `-k` and the
whole log read (and the frontend once more after the renderer built), the build had two classes of failure: the
frontend no longer compiled without `SM_GPU`, and a few spellings only GCC / libstdc++ reject. Fixed, and the Mac
build (build-fe, and an `SM_GPU=OFF` build to catch the guard ones) stays green:

| where | what | fix |
|---|---|---|
| render/drawlog.c | `GfxState` exists only with the SDL_GPU backend (gfx_pipeline.h): the hard error that stopped the renderer | the draw's state printed under `#ifdef SM_GPU` (the GL draws pass none) |
| frontend/app/flag.c | its SDL_GPU drawing (GfxProgram, layouts, passes) had no guard | compiled only with SM_GPU; without it `flag_init` returns false and nothing is drawn (the shell already logs "no animated background") |
| frontend/app/bakedart_gpu.h | `BaGameU` sat inside the SM_GPU guard but bakedart.c fills it for either backend | moved outside the guard |
| render/mesh_gl.c, app/backdrop_ult_smash.c | `glBlendEquationSeparate` implicitly declared: missing from gl_api.h's loaded list | added to `SM_GL_FUNCS` |
| frontend/app/postfx.c | `glClearDepthf` (GL 4.1 / ES) implicitly declared, its float promoted to double: undefined behaviour | `glClearDepth(1.0)` (GL 1.0, linked directly everywhere) |
| frontend/app/suitdraw.h | `suitdraw_variant_hash` declared `unsigned long long`, defined `u64` (`unsigned long` on LP64 Linux) | declared `u64` |
| session/ss_base.h | `_Static_assert` in pad.h reached a C++ file without sm_types.h's `static_assert` spelling (g++ rejects it) | the same spelling in ss_base.h |
| app/bumperstudio.cpp, app/nightpic.cpp | `fabsf` and `std::string` without their headers (libc++ includes them transitively, libstdc++ doesn't) | `<math.h>`, `<string>` |
| ui/stagesel.c, import/portrait.c (+ test) | `[MGAME_COUNT]` initialisers with a sixth value for five games | the sixth dropped (never read) |

Tooling (tools/linux):
- `sync` copied the checkout's git-ignored media (data/themes/*/media, data/tv/media, ...): 734 MB from the main
  checkout onto a disk with 807 MB free. It now leaves out what git ignores (110 MB from the main checkout,
  `SM_LINUX_SYNC_IGNORED=1` sends it).
- Every build was a full rebuild (866 files, 11 minutes there). Two causes, both the laptop's clock (no RTC battery:
  it says 2020): CMake's modules kept their 2025 release dates (`rsync -a`), so each configure regenerated the
  makefiles newer than every object (fixed: CMake copied with the machine's time, future-dated toolchain files
  touched before the configure); and the system headers in /usr/include, from 2021-22 packages, are themselves
  newer than the clock, so every object's `-MD` dependency list was always out of date (fixed: CMake's own
  dependency scanner, see "Status").
- `run.sh`: `$SM_RUN_CACHE` puts the import cache on another disk.
- `benchsum.py`: per screen fps, frame-time percentiles, sim ms per tick, render and swap, with RSS and CPU.

## Numbers

Brawl and Ultimate didn't run (see "Status"): Brawl needs its extracted game folder, not the encrypted disc image;
Ultimate needs `ultx`, which isn't built for Linux.

### Matches (warm cache)

| game | match | fps | frame ms p50 / p95 / p99 / max | sim ms/tick | render submit ms | swap ms | app CPU (one core) | RSS peak |
|---|---|---|---|---|---|---|---|---|
| SSB64 | 1v1 | 60.0 | 16.7 / 18.1 / 19.1 / 33.7 | 0.62 | 12.9 | 2.5 | 32% | 704 MB |
| SSB64 | 4P | 55.0 | 16.7 / 18.5 / 20.1 / 2314 | 0.65 | 15.6 | 1.4 | 52% | 744 MB |
| Melee | 1v1 FD | 41.9 | 24.4 / 28.2 / 29.5 / 2177 | 1.12 | 10.0 | 12.3 | 52% | 835 MB |
| Melee | 4P BF | 33.8 | 26.4 / 33.6 / 38.1 / 3056 | 1.29 | 16.2 | 11.6 | 65% | 934 MB |
| Smash 4 | 1v1 FD | 22.4 | 45.0 / 55.6 / 61.8 / 68.3 | 1.27 | 10.3 | 32.3 | 29% | 862 MB |
| Smash 4 | 4P BF | 8.3 | 120.3 / 138.4 / 144.9 / 164.2 | 1.64 | 21.5 | 96.9 | 29% | 1041 MB |

The match runs one tick per frame whatever the frame rate, so below 60 fps the game is in slow motion (the 4-player
Smash 4 match's 70 s took 557 s). The sim is never the problem: at most 1.6 ms a tick. The machine's two cores
were 21-45% busy. Melee and Smash 4 are GPU-bound (the swap waits for the GPU); SSB64 is bound by the GL driver's
CPU cost of submitting draws (its GPU frame is 4 ms).

GPU time per frame by section (`SM_GPU_PROF=1`, 1v1 FD unless noted, 300-frame average):

| game | GPU ms/frame | stage bg | stage | shadows | fighters | effects | other |
|---|---|---|---|---|---|---|---|
| SSB64 | 4.0 | 1.82 | 0.12 | 0.02 | 0.29 | 0.15 | clear 0.59, stage fg 0.95 |
| Melee | 20.6 | 7.70 | 3.56 | 5.89 | 2.60 | 0.10 | clear 0.51, ui 0.27 |
| Melee 4P BF | 22.7 | 4.27 | 3.36 | 8.85 | 4.99 | 0.27 | clear 0.51, ui 0.45 |
| Smash 4 | 41.4 | 5.71 | 17.68 | 9.15 | 5.92 | 2.25 | clear 0.51 |

What a smaller target or no shadows buys (1v1 FD, about 30 s each):

| game | 1280x720 | 960x540 | 640x360 | 1280x720, `SM_SHADOWS=0` |
|---|---|---|---|---|
| Melee | 38.1 fps | 49.6 | 60.0 | 51.0 |
| Smash 4 | 21.5 fps | 27.6 | 34.2 | 30.9 |

### Loads

| game | boot to first frame | first frame to match | total |
|---|---|---|---|
| SSB64 1v1, cold (first run on the machine: every game's tables, Mesa's shader cache empty) | 15.5 s | 27.9 s (shaders 23.7 s) | 43.4 s |
| SSB64 1v1, warm | 0.5 s | 0.2 s | 0.7 s |
| SSB64 4P (three new fighters) | 0.5 s | 6.5 s (shaders 6.2 s) | 6.9 s |
| Melee 1v1, cold | 0.5 s | 92.7 s (51 programs, 87.4 s compiling; sound 2.2 s) | 93.2 s |
| Melee 1v1, warm | 0.5 s | 7.0 s (one 6.5 s frame at the match's first draw) | 7.5 s |
| Melee 4P | 0.5 s | 16.7 s (shaders 14.1 s) | 17.2 s |
| Smash 4 1v1, cold | 0.5 s | 65.2 s (a 20.4 s sound build on the main thread, shaders 36.8 s) | 65.7 s |
| Smash 4 1v1, warm | 0.5 s | 2.7 s | 3.2 s |
| Smash 4 4P | 0.5 s | 61.0 s (shaders 44.6 s, models 2.1 s) | 61.5 s |

The first run's boot (15.5 s) is opening and tabling every game from the card: SSB64 1.0 s, Melee 1.0 + 0.9 s,
Smash 4 1.3 + 1.8 s, the models and importer 7.9 s. Warm, it is 0.5 s.

### Audio during loads and matches (the device's underrun counter)

| run | underruns | silence |
|---|---|---|
| SSB64 1v1 cold / warm / 4P | 0 / 0 / 1 | 0 / 0 / 14 ms |
| Melee 1v1 cold / warm / 4P | 7 / 0 / 7 | 142 / 0 / 142 ms |
| Smash 4 1v1 cold | 934 | 19.9 s (all but 57 ms of it in one 22.9 s LOADING frame) |
| Smash 4 1v1 warm / 4P | 24 / 33 | 505 / 689 ms |
| Melee rhythm fight | 4135 | 87.7 s |

### Character select

`tools/dev/csssweep.py` (headless on the laptop: a hidden window, no vsync wait; P1's cursor over 8 fighters a
game, 90-tick dwell, 8 skin flicks 4 ticks apart; caches warm from the matches above):

| game | hovers | hover to picture, median / max | hover to live model | placeholder frames | worst frame while the cursor moves | worst frame in all |
|---|---|---|---|---|---|---|
| SSB64 | 87 | 0 / 0 ms | 0 ms median (7 without one) | 22 | 2477 ms (p99 2477) | 2477 ms |
| Melee | 90 | 0 / 79 ms | none shown live | 0 | 391 ms | 536 ms |
| Smash 4 | 99 | 558 / 2201 ms (86 hovers never got their picture) | none shown live | 1000 | 50 ms | 435 ms |

SSB64's worst frames (2.2 and 2.5 s, ticks 1132 and 1137) are the first draw of a fighter's live model (Captain
Falcon, Pikachu): the render's shader builds, as in the match loads. On Smash 4 the pictures come late or not at all
in a 90-tick dwell: what the select screen shows meanwhile is the placeholder (1000 frames of it). No audio
underruns in any of the three.

### Rhythm fight

Melee, Fox and Marth, 120 BPM (`--rhythm-fight 120`): 14.9 fps, 40.5 ms a tick on average (the planner's rollouts),
ticks of 0.3 to 6.5 s on the main thread, 96% of a core, 87.7 s of silence in a 163 s run. It doesn't run usefully
on this machine.

## Top costs

Main thread (sampler.c, a 1v1 warm match, the match's steady stretch):

- **SSB64** (the main thread on the CPU 33% of the time: 5.4 ms a frame at 60 fps): the i965 driver 50% and its ioctls 13% (draw submission:
  `mesh_draw`, the images and HUD through `mesh_image_draw`), memcpy 7%, the house effects' `h_draw` 14% (fixed
  below: 0.77 ms a frame to 0.12), the N64 sequence player 2%. Render submit stays about 12.5 ms of wall time a
  frame, most of it waiting in the driver.
- **Melee** (the main thread on the CPU 41% of the time): the driver 49%, ioctls 15%, memcpy 8%; the engine's own cost is small (`mesh_draw`
  2.3%, `prog_want` 2%, animation under 2%).
- **Smash 4** (the main thread on the CPU 28% of the time): the driver 36%, ioctls 13%, memcpy 9%, `em_draw` 4.7%, `mesh_draw` 3.1%,
  `h_draw` 2.7%, skinning palettes 1.8%.
- **Melee's warm first frame** (6.5 s): draws into the driver (fighters 33%, the shadow pass 21%, the stage 14%);
  `INTEL_DEBUG=perf` reports no draw-time recompiles, so it isn't i965's state-keyed variants. Not found.

## What's too slow, and the likely fixes (ranked)

1. **GPU fill and shading in Melee and Smash 4** (20.6 and 41.4 ms a frame against 16.7). A render-scale setting
   (the 3D drawn at 50-75% and scaled to the window: the HUD and menus at full size) would put Melee at 60 fps at 50%
   and 50 at 75%, and Smash 4 at 34 / 28. Smash 4's stage alone is 17.7 ms on Final Destination (its per-pixel stage
   shaders), so it would also need a cheaper stage path to reach 60.
2. **Shadows**: 5.9 ms (Melee) to 9.2 ms (Smash 4) of GPU, 8.9 ms in Melee 4-player: a 1024x1024 float target
   drawn for every fighter. A smaller map or a low-quality option (or SSB64-style blobs) takes Melee from 38 to 51 fps.
3. **Shader compiles on a cold machine**: 23.7 s (SSB64), 87 s (Melee), 37-45 s (Smash 4) before the first
   match, on the main thread, the window frozen. Mesa's disk cache makes the next run fast (warm: 16-65 ms).
   Prewarming the programs while the menus show, or a GL program-binary cache of our own
   (`glGetProgramBinary`), would move or remove it.
4. **Smash 4's first sound build** (20.4 s on the main thread in LOADING, cold: the banks read and decoded
   from the WUA on a FUSE card) froze the app and starved the device for 19.9 s. That is AUDIO-STUTTER's
   area: the adapter build belongs on the importer thread, or its away section should let the device thread
   keep mixing (it mixed only 150 times in those 22.9 s).
5. **The rhythm fight's planner** (0.3-6.5 s ticks, 40 ms a tick average): RH-PREDICT's area
   (research/perf/rhythm_planner.md). On two slow cores the planner thread's turns still block the main thread; a
   per-machine search budget (rollouts scaled to the measured tick cost) would be the start.
6. **SSB64's draw submission** (12.5 ms of render submit for a 4 ms GPU frame): many small draws through the
   driver. Batching the HUD's and the images' quads, and fewer state changes per mesh, would give headroom for
   4-player (55 fps now).
7. **The character select's first draw of each live model** (2.2-2.5 s frames on SSB64) and Smash 4's late
   pictures (558 ms median, most hovers never showing theirs in 1.5 s): the program builds on the render thread and the
   pictures from the WUA on a slow card. CSS-LOAD's area (research/perf/css_load.md): the select screen's programs
   built ahead (they are a handful) would remove the stalls.
8. **Melee's warm 6.5 s first match frame**: not explained (see Top costs). A GL debug-output or apitrace run would tell.

## Status

- Build fixes (item 1): done. Mac build-fe and an `SM_GPU=OFF` build compile; ctest green on the Mac.
- Benchmark (item 2): done for SSB64, Melee and Smash 4. Not run:
  - Brawl: the app takes Brawl as its extracted folder only ("this is an encrypted disc image; extract the game to
    a folder first"), and the card holds the disc image. The player's extracted folder (6.7 GB on the Mac) would
    have to go onto the card.
  - Ultimate: the app needs `ultx` (tools/import/ultimate, Rust) to read data.arc; there is no Rust toolchain on
    the laptop (and no room for one on its disk) or a Linux target on the Mac.
- Fixed on the way: the menu-sound extractor's heap overflow (uisndx.c: a never-ending sound ran its last render
  chunk 256 frames past the buffer; on glibc it aborted the app the first time a game's menu sounds were
  extracted, which is how the first CSS sweep and one sampler run died; found with AddressSanitizer on the Mac,
  where it was silent), and the house effects' particle loop (vfx_house.c: 0.77 ms to 0.12 ms of main thread a frame,
  the same quads in the same order).
- The always-full rebuild from /usr/include's dates: build.sh now configures with CMake's own dependency scanner
  (`CMAKE_DEPENDS_USE_COMPILER=OFF`), which leaves the implicit system include directories out. After it, a build with
  nothing changed is 12 s (two files that include /usr/include/opus, an explicit include directory, and the link)
  instead of 11 minutes. Setting the laptop's clock (root: `sudo date -s ...`, or NTP) would fix it for every tool.
