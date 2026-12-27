# Automatic quality: the tier, the ladder and the governor

The player asked for settings that adjust to the machine on their own, tested on both test machines (2026-12-23, branch
AUTO-SETTINGS). This file has the design, what each knob buys on each machine, the governor's rules and why they ended up
that way, and what's left. The rules themselves are in FRONTEND.md §3.9, "Quality: the tier and the governor". The code is
in app/perfgov.[ch] (tier, ladder, governor), render/perfgl.[ch] (GL timestamps, the scaled scene target, the probe),
main.c (where the knobs apply), models.c (shadow quality) and overlay.c (the VIDEO rows).

Everything here is presentation. The sim, its tick rate, replays, netplay and the checksums never read the tier or the
level, and NETPLAY_BUILD_ID is unchanged. Two checks back this up:
- A fixed-seed match (`--seed 7`, `SM_SHOT_WORLD_TICK=1`) captured at the same world tick at levels 0 and 5 gives the same
  sim state, with only the drawing different.
- ctest passes (570 tests).

## The machines

| machine | CPU | GPU and API | display | notes |
|---|---|---|---|---|
| Linux laptop | Celeron 2957U, 2 cores at 1.4 GHz | Haswell HD (GT1), Mesa 21.3.2 i965, GL 4.5 | 1366x768 60 Hz, app at 1280x720 | games and cache on an SD card (research/perf/lowend_linux.md) |
| Windows PC | Boot Camp iMac (Intel) | Radeon Pro Vega 48, GL 3.3 ("FireGL") | 5K, app at 1280x720 | an unattended display sleeps and paces the swap to about 45 ms, so its runs use `--vsync 0` and frame time is cost |
| Mac | Apple M5 Max | SDL_GPU on Metal (the default); GL on Metal with `SM_GFX=gl` | headless | GL-on-Metal timestamps read 0, and SDL_GPU has none |

## The probe (tier)

The probe runs silently at the first launch and whenever the GL renderer string changes. It times two GL workloads, each
with `glFinish`: four runs, the first thrown away, the best kept.
- **Fill:** eight full-screen passes into a 1280x720 RGBA8 target, with a shader of 16 ALU iterations and 2 texture reads,
  blended.
- **Submission:** 3000 tiny draws, each with its own uniforms.

| machine | renderer | fill ms | submission ms | probe took | tier |
|---|---|---|---|---|---|
| Linux laptop | Mesa DRI Intel HD Graphics (HSW GT1), 4.5 core, Mesa 21.3.2 | 20.2 to 20.9 | 7.9 to 8.9 | 137 to 216 ms | LOW |
| Windows PC | Radeon Pro Vega 48, 3.3.13570 core, FireGL 19.30 | 0.56 to 0.88 | 1.64 to 2.02 | 27 to 56 ms | HIGH |
| Mac, GL on Metal | Apple M5 Max | 1.40 | 1.66 | 84 ms | HIGH |
| Mac, SDL_GPU | no probe | | | 0 | HIGH |

The thresholds (perfgov.c PROBE_*):
- **HIGH:** fill under 6 ms and submission under 6 ms.
- **MEDIUM:** fill under 18 ms and submission under 15 ms.
- **LOW:** anything else.

Both machines land with a wide margin. The PC is 3.5 to 10x under the HIGH lines, and the laptop's fill is 3.4x over the
HIGH line and just over the MEDIUM line. The MEDIUM band is a
guess, because neither machine is in it. A GPU about twice the laptop's would start at level 2 (85% scale, small shadow
map), and the governor corrects the guess within a match either way. Repeat probes on the same machine vary by about 50%
on the PC (0.56 to 0.88 ms fill), which is why the bands are wide. The tier only picks the starting level and the CSS
prefetch; the governor does the rest.

## The ladder and each knob's payoff

| level | 3D scale | shadow maps | bloom (Ultimate) | relative cost guess |
|---|---|---|---|---|
| 0 | 100% | 1024 | on | 1.00 |
| 1 | 100% | 512 | on | 0.92 |
| 2 | 85% | 512 | on | 0.78 |
| 3 | 75% | 512 | on | 0.68 |
| 4 | 75% | off | off | 0.55 |
| 5 | 60% | off | off | 0.44 |
| 6 | 50% | off | off | 0.36 |

- **Starting level:** HIGH starts at 0, MEDIUM at 2 and LOW at 4.
- **Prefetch:** the select screen's match-asset prefetch (models_set_budget and the CSS match prefetch) is the tier's: off on LOW.
- **3D scale:** applies on GL only. The scene draws into a smaller FBO, which is blit with bilinear filtering into the
  window before the HUD, so the HUD stays sharp.
- **SSB64:** its shadows are its own quads and never change.

Laptop, fixed levels (`SM_PERF_LEVEL`), 1v1 Mario vs Fox on Final Destination, CPU level 9, `--seed 7`, `--quit-at 1500`,
vsync on. Each cell is fps, then the median frame in ms:

| level | Melee | Brawl | Smash 4 |
|---|---|---|---|
| 0 | 36.0 / 27.6 | 26.3 / 36.8 | 20.5 / 48.6 |
| 1 (shadow map 512) | 39.3 / 25.3 | 27.9 / 34.7 | 22.0 / 45.1 |
| 2 (85%) | 43.6 / 22.8 | 32.4 / 30.0 | 25.1 / 39.7 |
| 3 (75%) | 48.2 / 20.6 | 36.8 / 26.4 | 27.5 / 36.3 |
| 4 (shadows off) | 58.5 / 16.8 | 41.0 / 23.7 | 35.1 / 28.3 |
| 5 (60%) | 60.0 / 16.7 | 50.9 / 18.9 | 41.6 / 24.0 |
| 6 (50%) | 60.0 / 16.7 | 57.8 / 16.7 | 46.0 / 21.8 |

What the laptop table shows:
- Every step pays on this GPU-bound machine.
- Turning shadows off (level 3 to 4) is the largest single step: 10 to 28% of the frame. Each fighter's shadow pass is a
  second draw of its whole mesh.
- Resolution pays roughly in proportion to the pixels.
- At level 6, Smash 4 is still GPU-bound at about 19 ms of GPU time, so the costs left there don't scale with resolution
  (see "What's left").

Windows PC, fixed levels, vsync off (fps and median ms):

| level | Melee | Ultimate |
|---|---|---|
| 0 | 254.8 / 3.9 | 73.3 / 12.6 |
| 4 | 519.4 / 1.9 | 81.4 / 11.3 |
| 6 | 519.5 / 1.9 | 81.8 / 11.2 |

On the PC the knobs halve Melee's frame, which doesn't matter at 250 fps. Ultimate barely moves: the knobs take about 10% off,
because its frame is the CPU's (12 ms of main-thread render work: the fighters' animation and skinning on the CPU, in
ULT-PERF's area). That is why the governor has to tell a CPU-bound frame from a GPU-bound one (next section).

## The governor's rules, and how they got there

The rules as shipped are in FRONTEND.md. What the tests taught, in order:
1. **Cost, not interval.** At vsync, or on the PC with its display asleep, the interval says nothing about headroom. The cost
   is max(main-thread work, GPU time); GPU time comes from two `GL_TIMESTAMP` queries read four frames later and never waited
   on. Without the GPU's time (SDL_GPU), the cost falls back to the interval, against 1.2x the budget.
2. **A 90th-percentile test walked the PC's Ultimate down the whole ladder** (0 to 6 within a match): its bursts of 28 to
   36 ms frames are about 10% of frames. The step-down quantile is now the 75th: a quarter of the frames must be over budget.
3. **A step judged by medians a few seconds apart is confounded by the fight.** The first fix judged each step after 5 s:
   undo it if the median didn't drop 7%. On the laptop that undid a Smash 4 step that did pay, because the next stretch of
   the fight was heavier (27 to 40 ms at the old level right after). With the GPU's time the governor no longer needs that
   test. It is kept only for SDL_GPU, where the interval is all it has. There, the knobs it undid are saved per game
   (`perf.futile.<game>`).
4. **GPU-bound has to be measured, not assumed.** Every knob is GPU work. A GPU timestamp span includes the GPU's waits for
   the CPU's commands, so a CPU-paced frame reads about the CPU's time there too (the PC's Ultimate: 12 and 12 ms). The
   laptop's GPU-bound frames read clearly longer than the CPU's (Smash 4: 7 ms CPU, 18 to 30 ms GPU). So a step down needs
   the GPU's 75th percentile over budget and the GPU's median over 1.2x the CPU's.
5. **The GPU's time arrives a few frames late**, so at the edge of a burst the two windows' quantiles part for a few frames.
   That still let the PC's Ultimate take one step. The condition now has to hold for 45 frames in a row.

The rules unchanged since the first version:
- Steps up are predicted from measured levels and need 30% headroom in a match, or 20% at the next match's start.
- A level the governor left isn't retried for two matches, so it can't oscillate.
- Changes wait for a safe frame: no hitlag, close-up or cinematic.
- The level is learned per game, so the next match starts where the last one ended.

## Before and after

Each run is a CPU 1v1 of Mario vs Fox, CPU level 9, `--seed 7`. Final Destination for every game except SSB64, which
uses its default stage. `--quit-at 3000`, and the first 120 match frames are left out (tools/linux/benchsum.py).
- **"Before":** the release binary at the branch point.
- **"After":** the branch, QUALITY on AUTO, one settings file for all five games. The probe runs once, and each game runs
  twice: the second match starts on the level the first one learned.

### Linux laptop (vsync on: the 60 Hz panel; below 60 fps the match runs in slow motion)

Each cell is fps, then the frame-time p50 / p95 / p99 in ms. ">25 ms" counts the frames over 25 ms.

| game | before | before >25 ms | after, 1st match | 1st >25 ms | after, 2nd match | 2nd >25 ms | levels (1st -> 2nd) |
|---|---|---|---|---|---|---|---|
| SSB64 | 60.0, 16.7 / 18.1 / 19.2 | 2 | 60.0, 16.7 / 18.0 / 18.8 | 1 | 60.0, 16.7 / 18.0 / 19.0 | 1 | 4, no change (SSB64 has no knob it uses) |
| Melee | 37.8, 27.1 / 30.5 / 33.6 | 2349 of 2849 | 59.3, 16.7 / 18.7 / 20.9 | 1 | 60.0, 16.7 / 17.8 / 18.8 | 2 | 4 -> 5 at 17.7 s; starts at 5 |
| Brawl | 25.9, 37.9 / 47.8 / 54.7 | all | 56.3, 16.9 / 22.9 / 26.1 | 57 | 57.5, 16.8 / 20.5 / 23.8 | 12 | 4 -> 5 -> 6 by 10.6 s; starts at 6 |
| Smash 4 | 20.9, 47.8 / 59.4 / 69.0 | all | 46.2, 21.6 / 25.9 / 27.1 | 240 | 47.0, 21.3 / 24.6 / 26.6 | 111 | 4 -> 5 -> 6 by 13.5 s; starts at 6 |
| Ultimate | 10.8, 86.9 / 95.1 / 104.0 | all | 26.6, 36.7 / 45.8 / 48.9 | all | 26.9, 36.7 / 40.8 / 44.2 | all | 4 -> 5 -> 6 by 22 s; starts at 6 |

- **Steady:** Melee and Brawl now hold 60 (or nearly), and Smash 4 roughly doubles to a steady 47.
- **Ultimate:** 2.5x faster, but at level 6 its frame is still about 24 ms of main-thread work plus 32 ms of GPU work. The
  ladder has no more to give there (see "What's left").
- **Governor changes:** at most two steps per game in the first match, and none in the second.
- **Which build:** the table's after runs used the build before the last three governor changes (the 75th percentile, the
  medians' ratio, the 45-frame run). The final build's rerun, on a fresh settings file, is below.

| game | final build, 1st match: fps, p50 / p95 / p99, >25 ms | 2nd match | levels |
|---|---|---|---|
| SSB64 | 55.3, 16.7 / 18.2 / 19.1, 2 (one 4.1 s stall, the card) | 60.0, 16.7 / 18.3 / 19.1, 1 | 4 |
| Melee | 58.5, 16.8 / 19.8 / 21.4, 1 | 60.0, 16.7 / 17.7 / 19.0, 3 | 4 -> 5 at 47 s; starts at 5 |
| Brawl | 53.6, 17.7 / 23.8 / 27.4, 82 | 57.6, 16.8 / 20.4 / 23.7, 12 | 4 -> 5 -> 6 by 33 s; starts at 6 |
| Smash 4 | 46.4, 21.3 / 26.1 / 28.0, 255 | 47.7, 20.9 / 24.6 / 26.1, 112 | 4 -> 5 -> 6 by 35 s; starts at 6 |
| Ultimate | 26.5, 36.7 / 46.8 / 54.2, all | 27.2, 36.4 / 40.3 / 44.2, all | 4 -> 5 -> 6 by 39 s; starts at 6 |

The 75th-percentile rule steps later in a game's first match: 30 to 47 s, against 10 to 22 s with the 90th. The fight's
early moments are lighter, so the first match runs slower for longer; from the second match on the level is learned and the
numbers are the same.
- **Brightness:** the laptop's screen brightness was lowered from 100% to 25% at 05:37 on the laptop's clock, during the
  second Ultimate match. The fixed-level table and the select-screen sweeps came after that change. Backlight power isn't
  in the frame's path; no difference is expected or seen (the second Ultimate match matches the first).

### Windows PC (`--vsync 0`)

Each cell is fps, then the frame-time p50 / p95 / p99 in ms.

| game | before | before >25 ms | after | after >25 ms | level changes |
|---|---|---|---|---|---|
| SSB64 | 655, 1.5 / 1.8 / 2.0 | 0 | 657, 1.5 / 1.8 / 2.0 | 0 | none, level 0 |
| Melee | 254, 3.9 / 4.3 / 4.6 | 0 | 253, 3.9 / 4.3 / 4.6 | 0 | none, level 0 |
| Brawl | 253, 3.7 / 5.5 / 6.0 | 1 | 254, 3.7 / 5.5 / 6.0 | 1 | none, level 0 |
| Smash 4 | 383, 2.5 / 3.2 / 4.2 | 0 | 385, 2.5 / 3.1 / 4.0 | 0 | none, level 0 |
| Ultimate | 73.5, 12.7 / 20.9 / 30.8 | 96 | 73.4, 12.7 / 20.8 / 31.7 | 98 | none: "over budget (p75 17.4 ms) but the GPU isn't the limit (p75 12.2 ms, the CPU's 12.1): no step", the same in the 2nd match |

The PC stays at the top tier and level 0 in every game, and the governor costs nothing measurable. Ultimate's 98 frames
over 25 ms are CPU bursts of 28 to 36 ms (main-thread render work), the same as before. Those are for ULT-PERF; GPU knobs
can't help them, as the fixed-level table shows.

### Mac (SDL_GPU, headless, no vsync)

Each cell is fps, then the frame-time p50 / p95 / p99 in ms.

| game | before | after |
|---|---|---|
| SSB64 | 850, 1.0 / 2.5 / 4.2 | 928, 0.8 / 2.3 / 3.5 |
| Melee | 406, 1.6 / 6.6 / 8.3 | 416, 1.8 / 6.0 / 7.8 |
| Brawl | 319, 2.6 / 6.4 / 8.3 | 316, 2.6 / 6.5 / 8.3 |
| Smash 4 | 358, 2.3 / 5.9 / 8.2 | 381, 2.3 / 5.0 / 6.9 |

The Mac is tier HIGH (no probe on SDL_GPU) and level 0 throughout, with no change; the differences are run-to-run noise.
Ultimate wasn't run on the Mac: the scratch cache has no Ultimate prep, and the player's own cache was left alone.

### The character select (laptop, Melee and Smash 4)

These come from tools/dev/csssweep.py: P1 over 8 fighters with a 90-tick dwell, then 8 costume flicks 4 ticks apart.
Prefetch on is tier HIGH (as before the branch); prefetch off is tier LOW (the laptop's default now).

Both runs are on a warm cache. An earlier prefetch-on run on a colder cache isn't comparable: its Smash 4 portraits took a
median of 1.6 s.

| game | prefetch | frames over 25 ms | worst frame | portrait wait, median / max | hovers with no portrait | placeholder frames |
|---|---|---|---|---|---|---|
| Melee | on | 1788 of 1794 | 164 ms | 0 / 110 ms | 14 of 96 | 64 |
| Melee | off | 1789 of 1794 | 290 ms | 0 / 0 ms | 8 of 96 | 16 |
| Smash 4 | on | 1814 of 1816 | 165 ms | 83 / 1985 ms | 76 of 101 | 620 |
| Smash 4 | off | 1813 of 1816 | 164 ms | 62 / 390 ms | 25 of 101 | 220 |

- **Frame time:** the select screen's frame is over 25 ms on the laptop whether prefetch is on or off. Its cost is the screen
  itself (CSS-LOAD's area this wave; research/perf/css_load.md).
- **Portraits:** with prefetch off they arrive much sooner. On Smash 4 the worst wait drops from 2.0 s to 0.4 s, and the
  hovers that never got their portrait drop from 76 to 25. On the laptop's two cores the match-asset prefetch competes with
  the portrait loads.
- **The cost of prefetch off:** the match's first load isn't started early. On the laptop that load is seconds either way
  (Ultimate's warm open is about 30 s from the card).
- **The tier rule:** LOW turns prefetch off; HIGH and MEDIUM keep it.

## What was done, partly or not

| item | status | notes |
|---|---|---|
| Probe at first launch and on a GPU or driver change | done | GL only; SDL_GPU starts HIGH |
| Governor with hysteresis, safe moments, learned per game | done | rules above |
| Render scale | done | GL only: the SDL_GPU backend has no scaled target yet |
| Shadows | done | map size, then off; SSB64's own shadows stay |
| Post effects | done | Ultimate's bloom is the only post effect in a match |
| Particles density | not done | there is no density knob: the effects systems spawn what the game asks for, and the laptop's frames aren't in them |
| LOD | not done | the imported models have no LOD chains |
| MSAA | not done | the match isn't multisampled: there's nothing to turn down |
| CSS prefetch | done | off on LOW, pinnable |
| CSS live panels | not done | CSS-LOAD's area this wave |
| Texture upload budget | not done | models_pump's 3 ms budget is unchanged; it didn't show in any laptop match profile once loading ended |
| Rhythm planner budget | not done, on purpose | it chooses the CPU players' inputs, so a machine-dependent budget would make the sim depend on the machine |
| Import background work | not done | not measured in this pass |
| Settings menu: AUTO with the tier, a pin per knob | done | SETTINGS > VIDEO: QUALITY, 3D RESOLUTION, SHADOWS, BLOOM (ULTIMATE), SELECT SCREEN PREFETCH |
| Brawl on the laptop | done | the extracted folder copied to the card (7.2 GB, 5325 files) |
| Ultimate on the laptop | done | ultx cross-built for Linux (static musl, zig cc) as a stage of tools/linux/build.sh; the Mac's labels and ACMD copied to the laptop's cache |

## What's left

- **Smash 4 and Ultimate on the laptop are still under 60** at the bottom of the ladder.
  - Smash 4 at 50% still has about 19 ms of GPU time, much of it costs that don't scale with pixels. Worth a GPU profile:
    the per-material passes, the skinning, the stage's background layers.
  - Ultimate has about 24 ms of main-thread work at any level: its animation and skinning on the CPU (ULT-PERF).
  - A level 7 (40% scale) would buy a few fps for Smash 4 and blur the image badly; not added.
- **The SDL_GPU backend has no render scale and no GPU timings.** On the Mac it doesn't matter. A slow machine on SDL_GPU
  would only get shadows and bloom, judged by the interval and the 5 s test.
- **MEDIUM is uncalibrated**: neither machine is in that band.
- **An Ultimate CPU fix would show directly**: the PC's Ultimate bursts (28 to 36 ms of main-thread render work, about 3%
  of frames) are the only frames over 25 ms on the PC.
- **Portability, fixed:** ultx now builds for Linux (static musl).
- **Portability, seen and not fixed:**
  - The release binary at the branch point printed `ult_lua: cannot read $SM_CACHE_DIR/ultimate/labels/lua_const.rs`
    on Linux, the Mac's default cache root, early in the Ultimate load. The branch build doesn't print it (no AUTO-SETTINGS
    change is involved, so something merged into release since fixed it).
  - Ultimate's first open from the SD card took about 214 s; the card's I/O is the limit.
