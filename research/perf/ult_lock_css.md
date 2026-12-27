# The Ultimate lock stalls and the PC's select screen (2026-12-24)

Two problems from the player's Windows PC joining a Mac room (nj3.log, 2026-12-23):

1. **The main thread waited on Ultimate's lock for seconds.** At tick 0 one sim tick took
   17.5 s (15.8 s of it waiting for the lock). At tick 767, when P1 picked Roy, a 16.5 s
   "prefetch" frame spent 14.1 s waiting. Meanwhile the victory sound extraction worker held
   the lock.
2. **Select-screen fighters were slow on the PC.** A model was ready 1.4-3.3 s after its
   request on the PC, against 70-185 ms on the Mac. The first ~150 select-screen ticks
   rendered at 50-170 ms a frame.

The PC: Windows 10, i5-9600K (6 threads), Radeon Pro Vega 48 on the SDL_GPU Vulkan backend.
The games are on a USB hard disk (D:) and the import cache is on the SSD (C:).

## How it was measured

The PC joined a headless Mac room as a bot (`--join - --relay <mac>:<port> --bot --game
ultimate --fighter roy --bot-hover 700 --rounds 1 --match-ticks 300`). The PC side ran:
- `SM_STUTTER_CSV` for one CSV row per frame,
- `SM_GPU_PROF=cpu` for a CPU breakdown of each long frame,
- `SM_CSS_LOADLOG=1` for the select screen's load lines.

Each run used a scratch settings file and a scratch `--cache-dir`. Before every run, the
scratch cache was put back to the same state: files the previous runs had made were removed,
and the player's cell picture pack was restored or deleted as the test needed. The PC got a
cross-built Release package (SM_DEV_TOOLS=OFF), the same configuration the player runs.

`summ.py`-style numbers below:
- **CSS ≥100** is the count of select-screen frames of 100 ms or more.
- **models** is the "ready after the request" time of the Ultimate fighters the bot hovered.
  It depends on which fighters the bot happened to hover and on cold files, so the per-import
  times are the cleaner comparison.

## 1. The lock

### Cause

The Release build (SM_DEV_TOOLS=OFF, which is the Windows package and every shipped build)
left out `engine/frontend/app/assetjobs.c`. `SM_DEV_APP_REGEX` in CMakeLists.txt listed it with
the developer tools, and `devtools_off.c` gave it empty stubs. `assetjobs.c` is not a tool. It
installs the asset cache's background builder (`asset_cache_want` → an importer job). Without
it, every match asset build ran synchronously on the main thread under every game's lock
(`asset_key_lock`), in two places:
- the select screen's lock-in prefetch (`frame_work` → `asset_cache_get`), which was the tick-767 stall;
- netplay's content round (`round_step` → `ref_hashes` → `asset_cache_get`), which was the tick-0 stall.

The victory sound worker (`victoryx`) holds a game's lock for a whole fighter. For Ultimate that
includes `ult_audio_create`, whose `ultx` runs against data.arc on the USB disk take seconds
each. Any main-thread take of that lock waited for all of it.

`SM_LOCK_TRACE=1` (new, importer.c) prints each distinct main-thread stack that took a game's
lock with a blocking call, once, and logs it again when it waited more than 4 ms. Two local
two-peer rooms on the Mac turned up these other blocking main-thread takes:
- `brawl_vfx_create` / `ssb64_vfx_create` through vicfx's `hook_draw`. Those two backends had
  domain 0, so they took no trylock.
- `play_song` (the menu music) after `mm_build`'s trylock had already been released.
- the results music's start (`sm4sh_music_start_song` and the others) with no trylock at all.

### Fixes

- **assetjobs.c is in every build.** It was removed from `SM_DEV_APP_REGEX` and its stubs were
  taken out of `devtools_off.c`. Asset builds now log "on a worker" in the Release build too.
- **Brawl and SSB64 victory effects.** Their vicfx backends name their game as the domain, so
  `hook_draw` trylocks and defers, as Melee's and Ultimate's already did.
- **Menu music.** `mm_build` calls `play_song` inside its trylock.
- **Results music.** The start and the jingle-to-results switch trylock the cue's game and
  retry next frame.
- **victoryx yields.** `importer_domain_wanted(domain)` reports whether an importer job of that
  domain is queued or running. Before each fighter, victoryx waits while one is (20 ms steps,
  at most 5 s), so a select-screen model import or an asset build doesn't queue behind a
  victory sound extraction.
- **Ultimate's victory sounds are fetched without the lock.** `vic_prefetch_ult` runs
  `ult_audio_prefetch` for the fighter's costumes (the same batches as the collect) before
  `one_fighter` takes the lock. The `ultx` runs then happen into a staging folder with no lock
  held, and the lock covers only the cache check and the renames. `ult_audio_prefetch`'s path
  table moved from a static to the heap so two threads can prefetch at once.

### Result

With these fixes the Mac rooms showed no blocking main-thread takes at all. On the PC, every
"after" run had no main-thread frame waiting on a game's lock. The gpuprof and stutter lines
name no lock wait, and the worst select-screen frame was 118 ms, caused by uploads, not a
lock.

| PC run | worst CSS frame | its lock wait | RESULT |
|---|---|---|---|
| before (base2, the player's release exe) | 22770 ms | 22133 ms on Ultimate's lock | desync=0 |
| after (diag2 / pop2 / pop5) | 116 / 119 / 118 ms | none | desync=0 |

## 2. The select screen on the PC

### Causes, measured

The breakdown lines added to `SM_CSS_LOADLOG` split each cell composite and each Ultimate
model import.

**Cell composites.** When the cell picture pack doesn't have a cell (a new bake, a new spec
or look, the first run), bakedart composites it on the render thread, one or more a frame.
On the PC one composite cost 40-110 ms:

| bake size | composite total | the pop-out mask | GPU composite (3 layer uploads) | downsamples |
|---|---|---|---|---|
| 1152² | 38-51 ms | 33-40 ms | 4-6 ms | ~1 ms |
| 1536² | 68-72 ms | 60-64 ms | ~7 ms | ~1 ms |
| 1920² | ~108 ms | ~97 ms | ~10 ms | ~1 ms |

Over 214 cells the totals were 11.1 s: 9.4 s for the pop-out mask (`bakeport_popout` +
`mask_cell`, CPU), 1.3 s for the composite (nearly all of it the layer uploads) and 0.16 s for
the downsamples. The layer uploads are not the problem. The pop-out mask, a full-resolution
CPU pass on the render thread, is.

**Ultimate model imports.** One fighter import took 610-740 ms on the PC and 50-75 ms on the
Mac. File traffic was ruled out: a temporary counter showed no `ultx` runs, about 40 cache
reads in 6-20 ms and about 35 existence checks in about 1.5 ms per import. Texture decode was
80-145 ms. The rest, about 520 ms, was in `import_mesh`'s vertex loop. That loop called
`getenv` four times per index (the `SM_ULT_VCLOG` / `SM_ULT_UVLOG` / `SM_ULT_MATLOG` debugging
switches). On macOS `getenv` is cheap. On Windows each call scans the environment block, so
about 40k indices × 4 calls came to about 0.5 s per fighter. Because the importer runs one job
per game at a time, every later hover queued behind it.

### Fixes

- **The pop-out mask is made on the bake worker.** `job_queue` copies the entry's `BakeSpec`
  (a plain value struct) and the main thread's `sk_taxonomy()` into the job. The worker that
  decodes the bake then runs `bakeport_popout` on it. `entry_work` uses the worker's mask only
  if the entry's spec is still byte-identical, and otherwise makes its own as before. A check
  build compared the worker's mask and rect with a main-thread `bakeport_popout` on the same
  bake for 64 cells: all 64 were identical.
- **The debugging switches are read once per mesh.** `import_mesh` reads them before the vertex
  loop instead of in it. Behaviour is unchanged.

### Result (PC)

Composites. These runs had no cell pack, so every cell was composited:

| run | CSS ≥100 ms | worst CSS | every portrait ready |
|---|---|---|---|
| base2 (player's exe, pack wiped) | 37 of 334 | 22770 ms (the lock) | 37.7 s after the first ask |
| diag3 (lock fixes, pop-out on the render thread) | 35 of 686 | 206 ms | 15.0 s |
| pop1 (pop-out on the worker) | 5 of 902 | 470 ms (see "Left") | 6.8 s |

In pop1 the 214 composites cost 2.4 s in total on the render thread (at most 44 ms each), down
from 11.1 s. The remaining 1.8 s is the layer uploads.

Model imports. These runs used the player's cell pack:

| run | Ultimate import (one fighter) | models ready (median / max) |
|---|---|---|
| pop2 (before the getenv fix) | 610-740 ms | 1360 / 3402 ms |
| pop5 (after) | 100-190 ms | 4153 / 6749 ms (see below) |

pop5's "ready" median is worse only because its bot hovered Bowser Jr. With the scratch cache
reset his files were cold, so his import ran `ultx` against the USB disk for 4.2 s, and the
fighters hovered after him queued behind it. The warm imports in the same run were 100-190 ms.
With pop2's hovers, the same queue would have shrunk by about 500 ms per fighter ahead.

The base run's select-screen frame rate also matters here: the PC renders the select screen at
about 31 ms a frame (p50) in every run. That is render plus swap plus GPU sync, with no single
cost standing out.

## Left

- **Model readiness is the upload, more than the import.** A warm fighter is imported in about
  150 ms, but its upload is spread over 11-28 frames by `models_pump`'s 3 ms budget. At 31 ms
  frames that is 0.4-0.9 s. Options: a larger budget while the select screen has slack, or
  the hovered fighter's upload first (the pump goes oldest first).
- **A cold Ultimate model holds the queue.** The model import's `ult_fs_fetch` runs `ultx`
  under Ultimate's lock and one job per game at a time, so a cold fighter (seconds on the USB
  disk) holds up every hover behind it. The fix would follow `ult_audio_prefetch`: fetch the
  model's files with `ult_fs_fetch_aside` without the lock, then import. It is moot for a warm
  cache, which is the player's normal state.
- **The live panel's first effects frame.** pop1 had one 470 ms select-screen frame when Duck
  Hunt's live panel built its effects (`cssload: live frame ... effects 436.7 ms`). That is the
  effects' first build on the render thread, not a composite or a lock.
- **The layer uploads.** Each composite uploads its three full-size layers through one-shot
  transfer buffers (`gfx_gpu_upload_texture_now`), 4-10 ms each on the PC. Uploading only the
  cell's crop, or reusing one transfer buffer, would cut most of that. It is not urgent now
  that the pop-out mask is off the render thread.
- **The loading screen and the first match frame** still take 1.2 s and 0.7 s of render CPU on
  the PC (pipeline builds and uploads). The match load was out of scope (the player finds it
  fine).

### A Vulkan pipeline cache and shader warm-up

SDL_GPU 3.4 creates its pipelines without a `VkPipelineCache` and has no property or call to
pass one in or read one back. The `gpu/spv` cache keeps the SPIR-V, not the driver's compiled
pipelines. A disk cache would need:
1. a patch to SDL's Vulkan backend (tools/windows already carries SDL patches): create one
   `VkPipelineCache` at device creation from a blob passed as a device-creation property, use
   it in every `vkCreateGraphicsPipelines`, and add a call that returns
   `vkGetPipelineCacheData` at shutdown;
2. the app storing that blob in the cache directory, keyed by the driver and device IDs (the
   header Vulkan puts in the blob lets the driver reject a stale one).

D3D12 has a similar library (`ID3D12PipelineLibrary`), and Metal has binary archives. Each
would be its own patch.

The select screen itself didn't show pipeline stalls in these runs. Its frames reported
"5 programs (5 new)" at most, and pipelines are built on workers (`gfx_pipeline_get`), so a
miss draws nothing for a frame or two rather than stalling. Warm-up would therefore mainly
help the LOADING and first match frames. That is SHADER-BG's work: it builds every game's
shaders in the background after import and caches D3D12 DXBC and GL program binaries. This
branch adds no warm-up and no pipeline cache.

## Diagnostics added

- `SM_LOCK_TRACE=1`: main-thread blocking takes of a game's lock, with stacks (not on Windows,
  where it names the domain only).
- `SM_CSS_LOADLOG`:
  - each composite's split (`composite`, `pop-out`, `downsamples`, `layer uploads`);
  - each Ultimate select-screen import's split (`model` with `its meshes` and `their textures`,
    `motions and framing`, `texture labels`).
