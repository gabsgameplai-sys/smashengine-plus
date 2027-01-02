# Shaders and portraits built in the background (OPT1223 SHADER-BG, 2026-12-24)

The player's ask: "building in the background sounds like the best option, a good thing would be to show the progress of
portrait renders and shader compilation on the games screen. i think each game's hex grid should be fully rendered before the
user can start a match though, because the roster grid css looking the way it does is important. skins and the full body
preview can be in the background."

What was built: a per-game program set made from the game files, a shader job that builds every set ahead on each machine, a
GL compile thread with a program binary cache, a D3D12 DXBC cache, a background portrait bake runner, the GAMES screen's
progress lines, and the grid gate (taken out 2027-01-01, see §3). The design is in docs/sdl_gpu_port.md "The shader job" and FRONTEND.md "Preparing a game".

## 1. How many programs each game needs

`portraitbake --progset --all --games G` loads every fighter x costume and every content stage of a game as a match loads them,
and records each upload's model-pass programs with the draw state they are drawn in (`mesh.h` records: the specialised program's
key plus blend, depth, cull and decal bits). The records are the same on every platform: the PC's scan (Vulkan) found the Mac's (Metal)
counts exactly, but for Ultimate's 2 models that failed to import there (211 records, 169 programs).

| game | costumes | stages | records (program x draw state) | programs | of which: default costumes / competitive stages / other costumes / other stages (records) |
|---|---|---|---|---|---|
| SSB64 | 48 | 10 | 60 | 32 | 26 / 12 / 0 / 22 |
| Melee | 123 | 10 | 172 | 107 | 62 / 43 / 2 / 65 |
| Brawl | 160 | 13 | 341 | 253 | 89 / 126 / 11 / 115 |
| Smash 4 | 464 | 60 | 262 | 129 | 32 / 26 / 1 / 203 |
| Ultimate | 722 | 75 | 212 | 170 | 39 / 36 / 8 / 129 |
| all | | | 1047 | 691 | |

- Costumes add almost nothing: a fighter's other costumes share its default costume's materials (2 to 11 records a game).
  The default costumes and the stages are the whole set.
- What a match meets besides (effects, items, articles, the HUD's and results' models) isn't in the scan: the app records it
  as it plays ("run" records, kept per game, or "shared" when no game claimed the upload). One Melee match added 45 such
  records, 27 programs (718 in all), none tagged by a game (shared.run); every other game's first match added none beyond its scan.
- Pipeline states (SDL_GPU): each record is built for the screen's and the 8-bit target's colour formats and the three ways a
  match draws (plain, the reflection's, the faded): 2967 pipelines for the 691 scanned programs.
- Scan time (warm import caches): Mac SSB64 0 s, Melee 1 s, Brawl 2 s, Smash 4 32 s, Ultimate 82 s. PC (games on a USB disk):
  SSB64 2 s, Melee 11 s, Brawl 9 s, Smash 4 126 s, Ultimate 2603 s (43 min: its fighters' imports weren't all in the copied
  cache, so most were imported from the archive; 2 of its 797 models failed and are left out).

## 2. Building them all, per machine

| machine | backend | all 691 programs | per program on a worker | kept where |
|---|---|---|---|---|
| Mac (M5 Max, 18 cores, other agents' load 6-9) | Metal | 12 s idle, 56-78 s under load (4 low-priority workers) | 65-450 ms | SPIR-V: import cache; MSL -> Metal: the system's Metal shader cache |
| Mac | GL | not built ahead (macOS's GL keeps no binaries: 0 formats) | ~20 ms each at load, on the main thread | nothing |
| PC (i5-9600K, Vega 48) | Vulkan | 219 s (690 programs, 2964 states) | 630 ms | SPIR-V (60 MB, 1510 shaders): import cache; pipelines: AMD's driver cache |
| PC | D3D12 | 460 s (690 programs, 2964 states) | 1330 ms | SPIR-V + DXBC (30 MB, 929 shaders): import cache; PSOs: the driver's cache |
| laptop (Celeron 2957U, Mesa 21.3) | GL | not measured (no game data mounted: see 5) | 0.2-0.9 s (lowend_linux.md) | program binaries (1 format) and Mesa's own disk cache |

What each driver keeps, and how to tell:
- **Metal**: the system compiles MSL per process and keeps the result in its per-app shader cache (the second process's
  `programs at` drops from 1.5 s to 80 ms below). Telling: `gpu_cold` against `gpu_warm` in the table in 4.
- **Vulkan (SDL 3.4)**: SDL creates pipelines with no `VkPipelineCache`, so the app can't keep them; AMD's and NVIDIA's drivers
  keep their own on-disk pipeline caches (AMD under `%LOCALAPPDATA%\AMD\VkCache`). The job creates each pipeline once and
  releases it, which fills that cache. Telling: the second process's pipeline builds are fast (4).
- **D3D12**: SDL builds PSOs with no cached blob; the drivers keep compiled shaders themselves (`%LOCALAPPDATA%\D3DSCache`).
  Ours is the HLSL -> DXBC step (d3dcompiler_47, ~5 ms a shader): DXBC is now kept in the import cache (`gpu/dxbc`), keyed by
  the linked HLSL, the stage, the profile and flags, and the loaded compiler DLL's path, size and write time.
- **GL**: programs link on a second context's thread (Mesa, Windows drivers), the binary kept (`glGetProgramBinary`,
  `gpu/glbin`, keyed by the program's sources and the driver's vendor | renderer | version string; one the driver rejects is
  linked again and replaced). macOS's GL reports no binary formats and serialises a link with the main context's uploads
  (420 ms frames with the thread on), so on the Mac GL links on the main thread as before and the job is off. Mesa's own disk
  cache also keeps the compiled shaders: on the laptop a cold uber-program link took 8.5 s, the next start 0.13 s with or without
  our binary.

Invalidation: the job's "done" set is keyed by `mesh_programs_identity()`: the record version, the mesh shader's source, the
shader chain's versions (glslang, SPIRV-Cross, the dialect) and the device's renderer string (SDL_GPU), or the GL driver string,
`GLC_VERSION` and whether the thread runs (GL). An app update that changes the shader or a driver update makes a new identity:
the job runs again by itself, and the old identity's done set is deleted.

Size bound (deleted oldest first at start, on a thread of its own, to 90 % of the bound): SPIR-V 384 MB, GL binaries 256 MB,
DXBC 256 MB. Per game on this branch: SPIR-V about 64 MB for all five games' 718 programs on the Mac (vertex + fragment, the
optimised variant), so 3-20 MB a game; a GL binary is 30-320 KB (the uber program 320 KB on Mesa); the program sets 212 KB for
all five; the done set 12 KB. (The player's Mac cache had 861 MB of SPIR-V, mostly older shader versions: the first start of
this build trims it to under 350 MB.)

## 3. The GAMES screen and the gate (taken out 2027-01-01)

- Each ready game's card has two lines with a thin bar under each, in the shell's theme colours (accent while it runs, dim when
  done): `PREPARING GRID 40% 2 MIN` (the gate) then `COSTUMES 120/350` then `PORTRAITS DONE`; and `SHADERS 120/253 40 S` then
  `SHADERS DONE`. With no baker beside the app the grid line says `GRID 8/12` (what the cache holds).
- Beside PLAY LOCAL and PLAY LAN: `PREPARING BRAWL 42%  ULTIMATE 10%` while any game's grid isn't ready.
- On the select screen, a hovered cell of a game still preparing is dimmed with `PREPARING` / `SSB64 40%` in the player's colour;
  A on it does nothing (`gameprep: P1's pick held back: ssb64's grid is still being made (0%)` in the log), and START is held for
  a player whose game isn't ready. Joining is never held. Mixed rosters: the other games' cells pick as usual; a not-ready game's
  cells show their pictures as they arrive (the official art or the placeholder until then) and can't be picked.
- **2027-01-01: the gate is out** (the player's call: no technical reason for it; a match never uses the grid's portraits, and the
  opponent's pick of a fighter this machine was still baking loaded fine). The hovered cell still shows `PREPARING` / `<GAME> N%`
  (not dimmed) and the line beside PLAY LOCAL/LAN stays; A and START work as on any cell. The two bullets above and the netplay rule
  below are the history.
- Netplay rule (until 2027-01-01): each machine gates only its own players' pads, before they reach the session. No sim, menu or wire change
  (NETPLAY_BUILD_ID unchanged). A player whose machine is still baking a game can't pick that game's fighters until it is done;
  the others pick and play as they like. That is the simplest fair rule: nobody waits on another machine's bakes, and no machine
  shows an unfinished grid to its own player as a pick.
- The grid bakes go first and alone: `portraitbake --fighters all --costumes 0` per game (the cells' own renders with the
  stills), SSB64's 12 cells in about 3 s on the Mac; then each game's other costumes (`--all`), then the program scan when a
  game has none. One child at a time, `--nice` (below-normal priority), `--jobs 1 --threads 2 --import-threads 1`; stopped while a
  match loads or runs and started again after (bakes already made are skipped).
- A grid phase that ran to its end opens the gate whatever it couldn't make: a failing bake never locks a game out.

## 4. First match per game, cold against after the job

`--quick --game G --fighter mario --fighter2 mario`, headless, the job off in the match run (`SM_SHADER_JOB=0`). "programs at" is
when the match's last program was built after the stage was first drawn (the LOADING barrier waits for it); "compiling" is the
builds' summed worker time. Cold = an empty `gpu/` (SPIR-V compiled from GLSL); warm = after a job run in an earlier process.

Mac, Metal (load 6-9 from other agents):

| game | cold: programs at (built, compiling) | after the job |
|---|---|---|
| SSB64 | 628 ms (12, 3.3 s) | 44 ms (12, 0.07 s) |
| Melee | 2194 ms (42, 16.2 s) | 996 ms (42, 7.2 s) first time; 65 ms once its 27 effect programs were recorded and built |
| Brawl | 1528 ms (34, 11.2 s) | 78 ms (37, 0.23 s) |
| Smash 4 | 1056 ms (15, 5.5 s) | 212 ms (15, 0.12 s) |
| Ultimate | 2113 ms (30, 13.3 s) | 313 ms (30, 0.23 s) |

The Mac's Metal cache isn't ours to clear, so "cold" here is SPIR-V cold with whatever the system's Metal cache already held
from earlier runs of this binary: the true first run is slower.

Mac, GL (no binaries, no thread): 220-1040 ms either way (12-42 programs at ~20 ms each on the main thread); unchanged.

PC (i5-9600K, Radeon Pro Vega 48, Windows 10; the games on a USB disk, the scratch cache on D:). "cold" wipes our `gpu/`; the
drivers' own caches (AMD's VkCache, D3DSCache) weren't ours to clear and held whatever earlier runs left. "-" = the match hadn't
started by tick 700 (the run's end):

| game | Vulkan cold | Vulkan after the job | D3D12 cold | D3D12 after the job |
|---|---|---|---|---|
| SSB64 | 1407 ms (12, 3.3 s) | 702 ms (12, 0.03 s) | 3331 ms (12, 10.5 s) | 247 ms (12, 0.2 s) |
| Melee | 7863 ms (44, 26.1 s) | 5919 ms (42, 15.8 s)* | - (133 programs pending at 9 s) | 6830 ms (44, 28.1 s)* |
| Brawl | 5644 ms (34, 16.2 s) | models last: 7323 ms (34, 0.09 s) | 11314 ms (34, 36.1 s) | models last: 9704 ms (34, 0.5 s) |
| Smash 4 | 3861 ms (15, 8.0 s) | models last: 11117 ms (15, 0.05 s) | 10042 ms (15, 29.2 s) | models last: 13614 ms (15, 0.3 s) |
| Ultimate | 17884 ms (30, 20.8 s) | models last: 47 s (30, 0.17 s) | - | models last |

\* Melee's match-time programs (below) weren't in the PC's sets yet: a first Melee match records them and the job builds them.

On the PC the programs stop being the long pole after the job: what's left is the models. Brawl's, Smash 4's and Ultimate's
stages load from the USB disk while the frames run at 2-4 a second ("outside our frame code"): Ultimate's stage takes 47 s
from its request with 0.3 s of import and 1.3 s of upload, spread over 83 frames. That is the release branch's behaviour too
(the release build's exe on the same machine and cache: 47.8 s; this branch: 47.4 s), and in the cold runs the same wait was
hidden behind the compile. It is a separate problem (the PC's frames during an Ultimate load), left for another pass.

Laptop: not measured. The card with its game files is not mounted (`/dev/sdb1`; mounting needs a password over ssh), so the
laptop could only run the app with no games: the branch's GL compile thread started on Mesa 21.3 / X11 (a shared context on a
hidden window), the binary format count was 1, the uber program's binary was written and read back.

## 5. Import's added foreground time

None by construction: the scan runs in portraitbake (a child process at below-normal priority), the job's builds on
low-priority workers (at most half the shader pool, `gfx_work_submit_low`), and the main thread's part is a poll of a few
atomics a frame and a cache read at start (the sets, 212 KB, and the done set). The Mac job run (691 programs over 78 s, the
shell showing) recorded 71786 frames with 0 hitches.

## What's left

- Found on the way: a `--cache-dir` or `$SM_CACHE_DIR` on another Windows drive (`D:\...`) turned the cache off (sm_cache_mkdirs
  tried to make "D:"); fixed on this branch.
- With the GRAPHICS: SIMPLE setting (SIMPLE-GFX) a match draws no stage models, so the stage programs the job builds go unused
  there; harmless, not skipped.

- Effects, items and articles aren't in the scan: a game's first match records them (Melee's 27) and the job builds them
  after. Scanning them needs the effect layers' model loads in portraitbake.
- The laptop's numbers (no game data mounted) and whether Mesa's GL serialises the compile thread's links with the main
  context's uploads as macOS's does (if it does, `SM_GL_COMPILE_THREAD=0` there too).
- A real disk pipeline cache for Vulkan / D3D12 needs SDL patches (research/perf/ult_lock_css.md "A Vulkan pipeline cache"); the
  job relies on the drivers' own caches.
- The Linux and macOS packages don't ship portraitbake (the Windows one does), so the bake runner (and, until 2027-01-01, the gate) is off there
  (the grid shows what the cache holds).
- Competitive stage lists (progset.c kStage1) are a short hand-written table by stage label; no such list existed in data/.

## The match's own programs first; effects and items (HITCH-LOADS, 2026-12-24)

- The job keeps its pause while a match loads or runs. A match's own programs don't queue behind it: they are compiled on the
  shader pool's normal queue (`gfx_work_submit`), which the job's low-priority builds (`gfx_work_submit_low`) never delay; a worker
  takes the job's work only when that queue is empty. The bloom's programs (postfx.c) are now built on that queue from the app's
  start instead of on the main thread at the first match frame.
- Effects, items and articles are still not in the scan. What scanning them takes: portraitbake would have to build each game's
  effect adapters for every fighter (their models are loaded in the adapters: Melee's `melee_vfx_create`, Ultimate's packages and
  effect model folders, `ult_vfx_models_defer` now lists every folder a package names) and the item and article models
  (models.c's article entries, the games' item tables), upload them with `mesh_programs_tag` set to the game's "run" tag and record
  what they meet. The app's "run" records already cover them after a game's first match, so the gain is the first match on a new
  machine only; not done here.
- On the PC the bloom's programs took 22 s on the shader workers with a cold SPIR-V cache while the match's mesh programs were
  compiling (5.7 s warm): the first match's opening frames on a new machine are drawn without bloom. The cost is glslang's
  (SPIR-V); a later run finds the SPIR-V in the import cache.
