# SDL_GPU on Windows and Linux (GPU-PORT, 2026-12-23)

The player asked for SDL_GPU on Windows and Linux. Until now only the Mac (Metal) built it, so the Windows and Linux builds drew with
GL and had no flag (app/flag.c). They also lacked the select screen's cell windows, the blend modes that read the picture, the
squeeze and shrink transitions and dst-out drawing. The design and the code changes are in docs/sdl_gpu_port.md "Windows and Linux".
This file has the measurements and what's left.

## The route per platform

| platform | builds | the driver it ends on | shaders |
|---|---|---|---|
| macOS | as before (Homebrew's libraries) | Metal | SPIR-V -> MSL |
| Windows (llvm-mingw on the Mac) | glslang, SPIRV-Tools and SPIRV-Cross static, vulkan-sdk-1.4.341.0, sha256-pinned (`build.sh spv`: 67 s at -j 6) | Vulkan by default; D3D12 if Vulkan fails or `SM_GPU_DRIVER=direct3d12` | Vulkan: SPIR-V as is. D3D12: SPIR-V -> HLSL 5.1 -> DXBC through the system's d3dcompiler_47.dll |
| Linux (built on the laptop) | the same libraries, built there; SDL3 with Vulkan | GL (no Vulkan driver on the laptop: falls back cleanly) | Vulkan: SPIR-V as is |

Why these routes:
* Vulkan with SPIR-V is the smallest route: no translation and no compiler at run time.
* For D3D12, SDL 3.4 takes DXBC 5.1 as well as DXIL. DXBC needs only the d3dcompiler_47.dll that ships with Windows 10 and 11. DXIL
  would need DXC shipped (about 20 MB). D3D12 is kept as the fallback for a machine whose Vulkan driver is missing or broken.
* The laptop (Haswell GT1, Mesa 21.3.2) has the Vulkan loader but no ICD: no `vulkan-intel` package and no icd.d directory. SDL
  reports "No supported SDL_GPU backend found!", and the app logs the fallback and runs on GL. We didn't install hasvk (no root, and
  1.2 GB free).

## Tests

**The gpu unit tests on the PC** (Radeon Pro Vega 48, driver 26.20.13001, over ssh, headless): `render_gfx_gpu`, `render_gfx_gpu2d`,
`render_gfx_gpu_mesh`, `render_gfx_vfx` and `app_gpu2b` all pass on Vulkan and on D3D12. They check exact pixels: blends, depth,
culling, the decal bias, skinning, float captures, flipped targets, effects, the canvas and readback. Before the fixes they found:
* Vulkan: a crash in amdvlk64.dll from an unbound sampler slot (crash handler + symbolised stack:
  `VULKAN_INTERNAL_BindGraphicsDescriptorSets` < `mesh_gpu_draw_impl`), and skinning broken by the integer vertex formats.
* D3D12: pipelines refused because of signature mismatches (fixed by `hlsl_link`), and the same skinning bug.

**Matches on the PC, headless, the gpu backend (Vulkan):** the app starts, imports and runs a match. SSB64 Mario vs Fox: a 1280x720
screenshot at tick 300 on both Vulkan and D3D12 (exit 0). Brawl, cold shader cache: 39 programs built, 16.7 s of worker time, the
match started 5.7 s after the stage was drawn. Warm, SSB64: 12 programs in 34 ms of worker time.

**The rest of the PC plan didn't run: the PC dropped off the network** ("No route to host", then "Host is down") while the
per-game screenshot set (Vulkan, D3D12, GL) was running. It didn't come back in the next 45 minutes. Not measured because of that:
the per-game matches and the select screen against the Mac, frame times against GL (fps, p50/p99), and the netplay room (Mac host,
PC on gpu). The scripts are on the PC (%USERPROFILE%\smashengine\gpuport\shots.cmd TAG GFX DRIVER, one.cmd), and the package is in
%USERPROFILE%\smashengine\gpuport\smashengine-windows-x64.

**Laptop:** the default backend falls back to GL with one line. The probe then gives tier LOW (fill 20.18 ms, submission 7.70 ms,
141 ms), as before. The home page with the flag draws on GL (headless capture). A Melee match started and quit at tick 600 (exit 0).

**Mac:**
* The flag on GL against SDL_GPU, home page at 2560x1440: 99.95% of pixels identical, max channel difference 6.
* A Melee match (Mario vs Fox, tick 300), the release build against this branch on Metal: 100.000% identical. The mesh shader's
  integer inputs changed nothing.
* The gpu ctests pass. ctest in build-fe (`-LE emulator -E "padrouter|ticklock|app_rotate|app_mute"`): 569 of 570 passed; the
  load-flaky `tools_app_replay_cpu` passes alone.

Nothing in the sim changed (rendering only). NETPLAY_BUILD_ID is untouched.

## What's left

* **The PC runs above**, once the PC is back: `shots.cmd vk gpu vulkan`, `shots.cmd dx gpu direct3d12`, `shots.cmd gl gl -`, then a
  live windowed match per game with `SM_STUTTER_CSV` on each backend (tools/linux/benchsum.py reads the CSV), and the netplay room.
  The default driver (Vulkan) should be checked against D3D12 in those frame times. The default is one #define
  (`GFX_GPU_DEFAULT_DRIVER`, gfx_gpu.c).
* **Render scale on SDL_GPU** (perfgov `perfgov_scaled` is GL-only). What it would take: the match scene drawn into an RGBA8 + D32F
  `GfxTarget` of the scaled size through `gfx_gpu_pass_push` (the mesh, effects and 2D pipelines already exist for RGBA8 with depth:
  the canvas variants). Then pop and draw it into the screen pass with a linear sampler (cssgpu's canvas blit). It also has to work
  with postfx's own gpu scene target (bloom and HDR draw the scene into a float target already, so the scaled size belongs there),
  and with the captures that redirect the screen (`gfx_gpu_screen_capture_*`). About a day with A/B captures.
* **GPU time on SDL_GPU.** SDL 3.4 has no timestamp queries. Fences polled at a frame's start only give a frame's resolution, and
  waiting on them from a thread isn't safe with SDL's drivers. The governor keeps its interval fallback on the gpu backend (as on the
  Mac). A real figure needs timestamp queries in SDL_GPU, or a native query through the driver's handles (Vulkan / D3D12 properties).
* The Windows frame limiter isn't on the gpu backend (vsync / present modes only). DXBC isn't cached: D3D12 runs the HLSL compiler
  for every program it makes. The PC's figure was 5.4 ms for a small program's two stages; a cold mesh program costs more.
* hasvk on the laptop: Mesa 21.3 has it in `vulkan-intel`. If it were installed, the app would try Vulkan there and fall back if
  device creation fails. Whether it would be faster than GL is untested.

## The D3D12 hang, found (D3D12-CRASH, 2026-12-24)

What happened on 2026-12-23 (event log): D3D12 SSB64, Melee and Smash 4 shot fine. Brawl's GPU hung at its first match frames.
Every mesh pipeline made after that failed with 0x887A0006, "amdkmdap stopped responding and has successfully recovered" was logged
at 19:58:57, and the Ultimate run right after froze the machine. The mesh pipelines are made on worker threads, so their failures
are where the hang was noticed, not where it happened.

**Cause:** SDL 3.4.10's D3D12 driver wrote descriptor tables past the end of its shader-visible heaps (docs/sdl_gpu_port.md "The
D3D12 hang and a lost device"). It wasn't in our shaders: the generated HLSL of Brawl's 39 programs and Melee's 49 (dumped on the Mac,
SM_GFX_DUMP_HLSL) use the same constructs, their loops are bounded, and their registers fit SDL's scheme. The debug layer, made to
log on Windows 10, showed the overflow on Melee's first match frame. The unpatched SDL also died there (the layer's break, 0x87D)
before we caught it.

**The PC runs** (Radeon Pro Vega 48, driver 26.20.13001.53002; headless; each written down before it ran):

| run | what | result |
|---|---|---|
| 1 | render_gfx_gpu_mesh on Vulkan, then D3D12 + debug layer | both pass; no debug messages |
| 2a-c | Melee D3D12, debug layer, unpatched SDL | exit 2173 (0x87D, the layer's break); then, logged: ERROR #646 CopyDescriptorsSimple outside a descriptor heap, on the first match frame |
| 2d | Melee D3D12, debug layer, patched SDL | screenshot; only the "clear values don't match" perf warnings |
| 3 | Brawl D3D12, debug layer, patched | screenshot, no errors |
| 4 | Brawl D3D12, no debug, patched, 300 ticks (the hang's run) | screenshot, no TDR in the event log |
| 5 | Ultimate D3D12, debug layer + stop at the first error, patched | screenshot, no errors |
| 6 | Ultimate D3D12, no debug, patched, 300 ticks (the freeze's run) | screenshot |
| 7 | SSB64, Melee, Smash 4 D3D12; Brawl, Ultimate Vulkan, 300 ticks | all exit 0 |
| 8 | the gpu unit tests (render_gfx_gpu, _gpu2d, _gpu_mesh, _vfx, app_gpu2b) on Vulkan and D3D12 | all pass |
| 9-10 | GL, and the lost-device defence end to end (SM_GPU_TEST_LOST=2, then a default start), in the interactive session | exit 3 and the record written, then GL with the log line and a screenshot |

D3D12 against Vulkan, same tick: Ultimate differs in 4 pixels. Brawl differs in 29288 (3%): the stage's under-structure grating
(an alpha-tested texture) is missing on D3D12 (/tmp/smashengine/D3D12-CRASH/shots; not kept). That is a D3D12 picture bug of its
own, not looked into here. Mario's idle frame also differs between the two runs.

**render_gfx_gpu_mesh's crashes in amdvlk64.dll** (19:38 and 19:40, Vulkan, the same offset 0x4a929): the crashing exes were linked
at 22:37 and 22:40 EST (their PE time stamps), before GPU-PORT's Vulkan fixes (commit 7e85d4893, 22:51). The test draws a mesh with
no textures, which left sampler slots NULL. SDL's Vulkan driver writes every slot into the descriptor set, and AMD's driver
dereferences a NULL one. The app's draws always had textures bound. `bind_all` (every slot below the stage's count gets a texture)
fixed it. On today's build the test passes on both drivers (runs 1 and 8). Nothing more to fix.

**GL over ssh:** smashengine.exe on GL dies at once with 0xC0000374 (heap corruption) when started from the ssh session, which has
no desktop. In the interactive session, through a one-shot scheduled task, it runs (run 9). The GL captures on the PC have to go
through a task.

**The driver** (web lookup only; nothing installed): the PC has AMD's 26.20.13001.53002 of 2020-01-07, Apple's Boot Camp driver.
AMD publishes newer Boot Camp drivers for Windows 10 for "iMac (Retina 5K, 27-inch, 2017-2020)", the model the Vega 48 is in:
"Boot Camp Unified Driver R6.3" 21.30.45.21 (2024-12-10) and "AMD Software: Boot Camp Driver for Windows 10" 21.30.44.22
(2025-06-17), on https://www.amd.com/en/support/graphics/mac-graphics/apple-boot-camp. The pages I found don't name the Vega 48 itself,
and AMD's own two pages disagree on which build is the newest. AMD's generic Adrenalin drivers say they are not for Boot Camp. An
update is the player's call. The patched SDL doesn't depend on it.

**What's left:** the Brawl grating on D3D12. Upstreaming the SDL patch (the compute bind has the same overflow). Caching DXBC
(Brawl's 39 programs take 29 s of compile time on D3D12 against 17 s on Vulkan). The frame-time comparison runs from GPU-PORT's list.
