# SDL_GPU backend

The renderer is SDL_GPU: Metal on macOS, Vulkan and Direct3D 12 on Windows, Vulkan on Linux. OpenGL 3.3 remains as the fallback
for a machine where no SDL_GPU device can be created (and for tools that never select a backend). Pipelines are explicit
objects that can be built ahead of time and off the main thread, which is why the engine moved here. The measurements that
shaped the design are in `docs/sdl_gpu_spike.md`; per-platform numbers are in `research/perf/gpu_port.md`.

## Layout

* `engine/render/gfx.h` is the backend seam, by file: a shared half (geometry, batches: `ddraw.c`, `ui_render.c`) and one half
  per backend (`*_gl.c`, `*_gpu.c`). Each renderer's GLSL body is ONE string compiled by both backends.
* `SM_GFX=gl|gpu` picks the backend. Unset means SDL_GPU wherever it is built (`SM_GPU` in CMake); a build without it stays on GL.
  If the SDL_GPU device cannot be created the app logs "falling back to GL", destroys the window and makes it again with GL
  (`gfx_backend_is_auto` / `gfx_backend_force_gl`, main.c's window/device loop); an explicit `SM_GFX=gpu` never falls back.
* The log line says which backend ran and why, e.g. `gfx: SDL_GPU (vulkan): the gpu backend (the default)`.
* Rendering is presentation: no renderer change touches the sim, and trace suites stay byte-identical.
* Never compile a pipeline inside a frame: build at init, in LOADING, or on a worker. A miss is logged (`pipeline miss`) and the
  draw falls back or is skipped.

## The hard part: the specialised mesh programs

`mesh_gl.c` generates GLSL per material structure at run time (the TEV stages become constants). The materials come from the
user's own game files, so these shaders cannot be compiled at build time, and SDL_GPU has no specialisation constants. The shader
path is therefore GLSL (Vulkan dialect) -> SPIR-V -> the driver's format, run on this machine, cached next to the import cache,
with a run-time path for a key found late (draws the uber program, builds async).

## Phase 1: the seam and device

`gfx_gpu.c` (device, swapchain or offscreen target, frame begin/submit, clear, readback, vsync, fence sync), `gfx.h`'s targets and
passes (both backends), the upload ring, `gfx_shader` (GLSL -> SPIR-V -> MSL / DXBC, disk cache, workers), `gfx_dialect` (the GL-style
to Vulkan-style rewrite), `gfx_pipeline` (state mapping, async registry, miss hook), and Dear ImGui on `imgui_impl_sdlgpu3`. Tests:
`render_gfx_dialect` and `render_gfx_gpu` (exact pixel compares of blend, depth, bias, load passes, float targets, upload budget,
shader cache, async).

Rules and limits:
* A renderer builds a `GfxState` and gets a pipeline (`gfx_pipeline_get`); a miss returns NULL and the renderer skips the draw or
  uses a fallback. There are no GL-style state setters.
* The SPIR-V optimiser is on by default (`SM_GFX_SPVOPT=0` switches it off). The cache key includes glslang's and SPIRV-Cross's
  versions; the MSL is not cached (re-derived in about 1 ms).
* Uniform block sizes are rounded up to 16 bytes. `gfx_read_pixels` on a live swapchain returns false (screenshots are headless).
* The screen and every target use D32F depth (Metal has no D24).
* `gpuprof` has no timer queries on gpu: CPU phases only.

## Phase 2a: the shell's 2D renderers

The shell (home, device, settings) and Dear ImGui draw on gpu. Ported: `ui_render` (the draw-list batch), `ddraw` (lines), `imgarray`
(portrait arrays) and the text drawing of `css/text.c`, each with a gpu half (`ui_render_gpu.c`, `ddraw_gpu.c`, `imgarray_gpu.c`,
`css/text_gpu.c`) next to the GL one.

* **Vertex ring** (`gfx_gpu_stream_write`): one GPU vertex buffer per upload slot (3, `$SM_GFX_STREAM_MB` each, default 8), bump
  allocated, reset when the slot comes round after its fence. SDL_GPU can't map a GPU buffer or copy inside a render pass, so the
  data goes through the upload ring's staging buffer, and a write made inside a pass ENDS the pass, records the copies and BEGINS
  THE SAME PASS AGAIN (all loads = load; `gfx_gpu_pass_sync` is the same split for any queued upload). Callers re-fetch
  `gfx_gpu_pass()` after a write; viewport and scissor set on the pass are lost (set them after the write); a pass with depth must
  have been opened with `keep_depth`. Over budget the write returns false, one log line a frame, and the draw is skipped. When the
  ring warns, `ring_report` lists the frame's writers by call site; `$SM_GFX_STREAM_LOG` logs the same every 300 frames.
* **Pipelines** (`gfx_gpu2d.[ch]`): a small fixed set built synchronously at each renderer's init, for the screen format with and
  without depth (`gpu2d_warm`: alpha, premultiplied, add, multiply, screen). In a frame `gpu2d_pipeline` only looks up by the open
  pass's formats (`gfx_gpu_pass_formats`). The "pipeline miss" lines at init are those builds; none appear after init.
* **GL-clip prelude**: a body compiled with `#define SM_GL_CLIP` gets its vertex `main` wrapped by
  `gl_Position.z = (z + w) * 0.5` in `gfx_shader.c`, so GL projection matrices work unchanged.
* **Textures and samplers**: `imgarray` is a 2D-array texture (BC3 where the device takes it, RGBA8 with `SM_NO_S3TC`), uploaded
  through the upload ring (a layer over the frame's budget is dropped with a log line). Samplers are `gfx_gpu_sampler(linear, mips,
  repeat)`, cached. The text atlas is an R8 texture with a CPU shadow; glyphs rasterised during a pass go up as one band of rows.
* **The shell's pass**: `render()` opens the screen pass (`no_depth`) after `gfx_clear` and closes it before ImGui's own pass.
* `UI_CMD_IMAGE`, `UI_CMD_MODEL` and `UI_CMD_PORTRAIT` have no gpu hook in `ui_render`; it skips them with a once-per-kind log line.

## Phase 2b: the character select

The select screen draws on gpu: background (layers, scene, combine, bloom, grade), hex grid, cells with their baked portraits, text
with every blend mode, player panels, cursors and bar. Ported: `css/bg.c` (`css/bg_gpu.c`), the portrait compositing and rim light
of `css/draw.c` (`draw_gpu.c`), `css/cssview.c`'s image and clip backgrounds, the text blend modes that read the target
(`text_gpu.c`), and `bakedart.c` (`bakedart_gpu.c`). Shared plumbing is `css/cssgpu.[ch]` (the canvas, a fullscreen-pass helper,
pipeline modes).

**The canvas.** On GL the select screen draws into the bound framebuffer. On gpu it draws into an RGBA8 target of the screen's size
(with depth, opened `keep_depth`): the swapchain image can't be sampled or copied, and the rim light, the text modes and the grade
need a texture. `cg_frame_begin` ends the screen pass, `cg_frame_end` draws the canvas into the screen and leaves that pass open.
On a live BGRA swapchain the canvas is the one RGBA8 and the 2D renderers also warm pipelines for it.

**Orientation (the rule).** SDL_GPU render targets have row 0 at the top; GL's have row 0 at v = 0. A pass whose target is later
SAMPLED or read back is compiled with `SM_RT_FLIP` (`gfx_shader.c`: the vertex wrapper negates clip y), so that target's memory is
exactly what GL's holds and every shader that samples it (`gl_FragCoord`, `texelFetch`) stays as written for GL. The canvas and the
screen are natural. A body tells them apart by `#if defined(SM_GPU_BACKEND) && !defined(SM_RT_FLIP)`: the grade's grain remaps
`gl_FragCoord.y` (`FRAGXY`), the portrait shader negates `dFdy` (`DFDY`), the copy shader flips v when its source is natural
(`SRC_NATURAL`). Tested by exact pixels (`app_gpu2b`).

**gfx_gpu additions** (tested in `app_gpu2b`): `gfx_gpu_readback_*` (a download buffer and fence shared with the upload ring: start after a
pass, poll on later frames, never wait), `gfx_gpu_generate_mips`, `gfx_gpu_pass_interrupt` / `gfx_gpu_copy_texture` (end the pass,
record outside-a-pass commands, resume loading), `gfx_gpu_target_create_levels`, `gfx_gpu_upload_texture_now` (a transfer buffer of
its own, for a piece the ring can't take), `gfx_gpu_screen_readable`.

**Background.** Every pass of `bg.c` is a pass over a `GfxTarget` (layers at half res, scene with supersampling in RGBA16F + D32F,
combine, five bloom levels, the 160x90 brightness map), sampled by the next. The flame worker keeps its thread in `bg.c`; the gpu half owns
the RG16F flame textures and uploads the worker's buffer in bands of at most 4 MB a frame through the ring while the old textures stay
bound, then the roles rotate and the cross-fade starts. Screenshot runs (`bg_set_sync`) use `gfx_gpu_upload_texture_now`. Ribbons go
through the vertex ring before the scene pass opens, so that pass never splits.

**Portraits.** `draw_gpu.c` draws the fan through the ring into the canvas (premultiplied), the baked textures sampled with their
mips. `bakedart.c`'s textures are `uintptr_t` (GL names or `GfxTarget*`). Cell-cache uploads go through the ring and defer when the
frame's budget is spent; a composite uploads its layers with `gfx_gpu_upload_texture_now`, runs the composite and downsample passes
into mipped targets, and generates mips on the GPU. The cache save reads a texture back with a blocking `gfx_target_read` (a rare,
background-timed path).

**Text blend modes.** Overlay, soft light and difference copy the open pass's target before each such group
(`gfx_gpu_copy_texture`) and sample the copy as `u_dst`. A live swapchain can't be copied, so those modes then draw as normal with
one log line (the select screen draws into the canvas, which can).

**Pipelines.** All (program, blend, target format) pipelines are built at init (`gfx_pipeline_get_sync`): the 2D renderers' 12 plus
the select screen's 16 are 28 headless, and 42 on a live BGRA swapchain. No compile happens in a frame.

## Phase 3: the effects pass

`engine/render/vfx_gpu.[ch]` is `vfx_gl.c`'s twin: the same draw list and GLSL body (`vfx_glsl.h`, included by both), chosen in
`effects.c` by `gfx_backend_is_gl()`. It covers billboard, directional and free particle batches, blend alpha / add / subtract, the
GX alpha test, per-op depth test and write, nearest / wrap / mirror per axis, the second-texture mask and frame-buffer refraction.
Model ops (`VFX_OP_MODEL`) go to the mesh renderer through `vfx_gpu_set_models`, installed by `effects.c` before `vfx_gpu_init`.
`$SM_NO_FX=1` turns effects off on either backend.

* **Pipelines**: 3 fragment programs (plain, mask, FB) x 3 blends x 4 depth states (no attachment; attached with no test; test;
  test + write) = 36 per colour format, built synchronously at `vfx_gpu_init` (72 on a live BGRA swapchain). A frame only looks
  up; a miss skips the op and is counted (`vfx_gpu_stats`). ZWRITE without ZTEST writes no depth, as on GL.
* **Vertices and textures**: one `gfx_gpu_stream_write` of the frame's list per `vfx_gpu_draw` (the pass splits once), ops draw with
  a vertex offset. Textures are a handle table over RGBA8 `SDL_GPUTexture`s uploaded through the ring; one that doesn't fit the
  frame's budget is retried at the next draw. 18 own samplers; 1x1 white and black dummies fill unused slots.
* **Refraction**: the first FB op of a `vfx_gpu_draw` copies the open pass's target into its own texture (`gfx_gpu_copy_texture`);
  later FB ops of the same call sample that copy. Effects draw into the screen or the canvas, never into a target sampled later, so
  no `SM_RT_FLIP` variant is needed. On a live BGRA swapchain (not copyable) FB ops are skipped with one log line.
* **Integration**: the match's screen pass has a depth attachment opened with `keep_depth`; effects draw after the meshes and before
  the HUD, test (LEQUAL) against the meshes' depth, and use the same `SM_GL_CLIP` remap, so effect matrices need no change.
* `render_gfx_vfx` (label `gpu`) checks each blend, the alpha test, depth pass/fail/tie, the mask, wraps, FB copy and depth kept
  across a split by exact pixels. The `vfxreplay` tool draws recorded draw lists (`SM_VFX_DUMP=dir` in the app, `vfx_dump.[ch]`) or a
  synthetic scene (`--synth`) on either backend, for an A/B.

## Phase 4: the mesh renderer

Everything of `mesh.h` has a gpu twin in `engine/render/mesh_gpu.c`: a full match (stage, fighters, items, articles), the select's
live 3D fighters, the studios' mesh previews, the Melee stage reflection target, and the capture layers with float readback.
`mesh_gl.c` keeps the public functions and forwards when `gfx_gl_active` is false (`mesh_priv.h`).

**The one GLSL body.** `mesh_glsl_src()` is the string GL compiles; the specialisation header (`#define SPEC`, constants, the
`SPEC_STAGES` macro) comes from `mesh_spec_header(ProgKey)`. The body has three `SM_GPU_BACKEND`-guarded pieces: `u_ypol` (the vertex
stage multiplies clip y by it: -1 in a pass into a target that is later sampled), `u_dfdy` and `SM_DFDY(x)` (the sign of the fragment
derivative in y; the normal map's frame and the capture's face normal read it). On GL `SM_DFDY(x)` is `dFdy(x)`.

**Programs and pipelines.** `mesh_upload_begin` calls `mesh_programs_want`: each draw's `ProgKey` gets a slot and its program
compiles at once on the worker pool (`gfx_shader_compile_async`, SPIR-V cached in the sm_cache by hash). The slot's wanted STATES (a
`GfxState`: depth test / write / func, cull and front face, GX blend factors via `RM_BF_*`, the decal bias, formats) come from the
draw's flags in the views a match uses: the screen's pass with depth, the same with `no_depth`, the drop shadow's, and on a live BGRA
swapchain the canvas's RGBA8. When the program is in, its pipelines are queued quietly (`gfx_pipeline_prewarm`). The uber program is
built at init on the calling thread (`gfx_pipeline_prewarm_sync`), and each material's states are also queued for it, so the shared
program draws a material whose own pipeline isn't there yet, with nothing compiled on the main thread after init.

`mesh_programs_pump(budget)` polls (a budget of 100 ms or more waits, bounded: the screenshot barrier), `mesh_programs_pending`
counts compiling programs plus pipelines in flight, and `mesh_programs_stats` feeds main.c's LOADING barrier. A state nobody
predicted (a flipped target's, an animated material's) is a logged `pipeline miss mesh <hash>` and a skipped draw until the worker is
done; it is also written to a MANIFEST in the import cache (`gpu/meshstates`, material key -> states, read at the next start) so the
next run builds it with the model's. `mesh_programs_want_target` queues the flipped states of a model also drawn into a `MeshTarget`
(Melee stages with a reflection).

**Uniforms, palettes, uploads.** Each program keeps a std140 block per stage (offsets by reflected name once): the view's written
once per `mesh_draw`, the material's per draw, pushed whole before each draw. The bone palette (up to 16384 slots) and the recolour
table are RGBA32F textures fetched with `texelFetch`. They, the vertex buffers and the model textures are uploaded on a command
buffer of their own (`gfx_gpu_side_upload_*`: acquired, copy pass, submitted at once; legal inside the frame's open render pass, so
no pass split on a tile GPU). Textures are RGBA8, no mips; formats used are RGBA8, R8, RGBA32F, a 3D RGBA8 (the LUT) and D32F.
Also in gfx: `gfx_pipeline_prewarm / _prewarm_sync / _peek`, `gfx_gpu_pass_push / _pop` (a nested pass into another target and back),
`gfx_gpu_pass_serial`.

**Passes, depth, orientation.** The screen's pass carries depth: main.c opens it with `depth_load = CLEAR`, `clear_depth = 1`,
`keep_depth = true`. A `MeshTarget` is a `GfxTarget` (RGBA8 or RGBA32F + D32F) drawn through `gfx_gpu_pass_push`; its passes are
FLIPPED (`u_ypol` = -1, the pipeline's front face swapped, `u_dfdy` = +1), so the target's memory is GL's (row 0 = bottom),
`mesh_target_read` returns rows bottom-up, and every model sampling it (the Melee reflection's `RM_TG_PROJ`) is unchanged. The flip is
pipeline state, not a second program. `mesh_viewport / scissor` stay in GL terms (bottom-left origin) and are re-applied whenever the
pass changed. `mesh_viewport(..., clear_depth)` and `mesh_clear_color` are full-screen triangles at the far plane under the scissor.
The decal is `glPolygonOffset(-1, -2)` as a pipeline bias; with D32F the constant unit is one ulp of the largest depth in the
primitive, matching GL's 24-bit unit where scenes live (near depth 1).

**The studios.** Dear ImGui's gpu backend takes the `SDL_GPUTexture*` as the texture id: `mesh_target_native / mesh_image_native`
(the GL name on GL, the pointer otherwise) and `mesh_blank_native` replace the GL-only accessors in the studios' `tex_id`.

**Tests.** `render_gfx_gpu_mesh` (label gpu, exact pixels): point-sampled textures and a two-stage TEV material through the shared and
the specialised program (identical images, and the shared one drawing before the specialised pipeline is ready); GX blend factors;
depth LEQUAL / GEQUAL; culling and the mirror flag; the decal bias; skinning; the float capture read back bottom-up; a target sampled
by a model in a second pass; the SPIR-V cache.

## The select screens' game flames

Smash 4's and Ultimate's character-select flames (`backdrop_sm4sh_flame.c`, `backdrop_ult_flame.c`, the `sm4sh_flame` /
`ultimate_flame` theme backgrounds) each have a gpu half next to their GL one. Smash 4's goes through `tri2d.h` (the atlas's coverage
uploaded as white with it in alpha) and cuts its clip-depth masks on the CPU to whole pixels instead of scissors. Ultimate's compiles
its two GLSL bodies through `gpu2d` with no vertex buffer (corners from the vertex index), uses sRGB textures for the game's `^s` ones,
and cuts `--own-mask` (the game's cells) with one scissored draw per cell instead of a stencil. Neither honours a caller's stencil
`mask` on gpu. `backdropshot` honours `$SM_GFX` (default GL there); ctest `app_backdrop_*_gpu`.

## Windows and Linux

SDL_GPU is built on all three platforms; measurements are in `research/perf/gpu_port.md`.

**The shader chain per platform.** The GLSL bodies, glslang and the SPIR-V cache are the same everywhere. What follows the SPIR-V
differs by driver (`gfx_shader.c` `make_shader`):

| driver | format SDL is given | how |
|---|---|---|
| Metal (macOS) | MSL | SPIRV-Cross MSL |
| Vulkan (Windows, Linux) | SPIR-V | as is: the dialect's sets 0..3 are SDL_GPU's |
| D3D12 (Windows) | DXBC, shader model 5.1 | SPIRV-Cross HLSL 5.1, then `D3DCompile` from the system's d3dcompiler_47.dll, loaded on first use |

DXIL is not used: it would need DXC (about 20 MB of DLLs) next to the exe, and SDL's D3D12 driver takes DXBC 5.1. SPIRV-Cross at
SM 5.1 writes "set N, binding k" as `register(tk/sk/bk, spaceN)`, which is SDL's D3D12 register scheme. D3D links a pixel shader's
input signature to the vertex shader's outputs register by register (only trailing elements may be left out), but SPIRV-Cross writes
each stage's own interface; `hlsl_link` rebuilds the pixel shader's input struct in the vertex output's order, with unread outputs as
renamed, unread members. Compiled DXBC is kept in the import cache (kind "dxbc", keyed by the linked HLSL, stage, profile, flags and
the loaded d3dcompiler's path, size and write time); `SM_GFX_DXBC_CACHE=0` compiles every time. `SM_GFX_DUMP_HLSL=DIR` writes the
linked HLSL on any platform.

On Windows the device asks for SPIR-V | DXBC and prefers Vulkan (`GFX_GPU_DEFAULT_DRIVER`); if that fails SDL tries the others.
`$SM_GPU_DRIVER=vulkan|direct3d12` forces one driver and turns that fallback off.

**Dialect rules the other drivers need.**
* The mesh's bone index and normal arrive as integer vertex formats (USHORT2, BYTE4). Vulkan and D3D12 feed those only to integer
  inputs, so on `SM_GPU_BACKEND` they are declared `uvec2 a_bone_u` / `ivec4 a_nrm_i` and converted (`mesh_gl.c`). GL is unchanged.
* Every sampler slot below a stage's count gets a texture in a mesh draw (`bind_all`: the 1x1 white where nothing was bound), because
  SDL's Vulkan driver writes them all into the descriptor set and some drivers crash on a NULL one.

**Builds.** `tools/windows/build.sh` (`deps`, or `spv` alone) and `tools/linux/build.sh` (`spv`) build glslang, SPIRV-Tools and
SPIRV-Cross statically, all from one pinned Vulkan SDK tag with sha256 checks. CMake searches `SM_GPU_PREFIX` first. SDL loads the
Vulkan loader at run time, so a machine without Vulkan still starts (and falls back to GL).

**The perf probe** (`perfgl.c` `probe_gpu`): the same fill and submission workloads as GL, on a command buffer of its own, each timed
until its fence signals, with the GL tier thresholds. The renderer string is "SDL_GPU <driver> | <device> | <driver version>", so a
new GPU or driver probes again. App-side, `flag.c` draws the main menu's flag on GL with the same GLSL, so a machine that falls back
to GL keeps the background.

**Known gaps:** render scale and GPU timestamps on SDL_GPU (`research/perf/gpu_port.md`), the Windows frame limiter on the gpu backend.

## The D3D12 hang and a lost device

**The hang was SDL's.** SDL 3.4.10's D3D12 driver copies a draw's descriptor tables into shader-visible heaps of 65536 views and 2048
samplers, but only checks that a heap isn't full when a table begins, so a table crossing the heap's end is written past it (a mesh
draw binds up to 19 samplers). What the GPU reads then depends on what lies past the heap: a device hang on some GPUs. The fix is
`tools/windows/sdl3-d3d12-descriptor-heaps.patch`, which `build.sh` applies to a copy of `$SM_SDL3_SRC` (a hash marker rebuilds SDL when
the patch changes): before a draw's bind, if every table rewritten wouldn't fit in the current heaps, both heaps are switched and every
table rewritten into the new ones. Vulkan and Metal are untouched; only graphics binds are patched (no compute is used).

**A lost device** (`gfx_gpu.h`): `gfx_gpu_note_failure(where)` reads a failed SDL call's error for DXGI_ERROR_DEVICE_HUNG / REMOVED /
RESET / DRIVER_INTERNAL_ERROR or VK_ERROR_DEVICE_LOST. It is called where pipelines and shaders are made, at submits, at command buffer
and swapchain acquires, and at the side uploads. The first one is logged ("THE GPU DEVICE IS LOST") and latches the loss: from then on
nothing is sent to the device. The app saves `gfx.gpu_lost=<SDL_GPU driver | device | driver version>` and quits (headless capture
runs exit 3). At the next start, a default start that makes a device with that same string destroys it and falls back to GL, with a
log line; a different string (a new driver or GPU) clears the record and tries the gpu backend again. `SM_GFX=gpu` tries it
regardless. `SM_GPU_TEST_LOST=N` fakes a loss at frame N.

**Debugging D3D12:** `SM_GPU_DEBUG=1` turns on the D3D12 debug layer. On Windows with it on D3D12, `gfx_gpu.c` opens the same device
again with the layer's breaks off, logs its messages at every frame submit and every pipeline made (`d3d12 ERROR #646 (mesh
2e2ffd51): ...`), and catches the 0x87D break exception. `SM_GPU_DEBUG_STOP=1` treats the first ERROR as a lost device.
`SM_D3D12_AGILITY=VERSION[:PATH]` loads a vendored D3D12 Agility SDK through SDL's device factory.

## The shader job

Every game's model-pass programs are built ahead on each machine, in the background, so a match's LOADING finds them made
(`research/perf/shader_bg.md` has the counts; FRONTEND.md "Preparing a game" the screens).

**Records** (`mesh.h` `MeshProgRec`, `mesh_priv.h` `ProgRec`): a specialised program's `ProgKey` and the draw-state bits a draw makes
its pipeline from (depth test / write, blend and factors, cull, decal, the second layer), 192 bytes, versioned
(`MESH_PROGREC_VERSION`). `mesh_programs_observe` reports each upload's records with the caller's tag (`mesh_programs_tag`);
`mesh_progrecs` lists a model's. A game's set is two import-cache entries (game "gpu", kind "progset", keyed by the game image's
fingerprint): `<game>.scan`, which `portraitbake --progset` writes (every fighter x costume and content stage loaded as a match loads
them), and `<game>.run`, what the app's uploads met besides (effects, items; `shared.run` when no game claimed the upload).

**Warm-ahead** (`mesh_programs_warm`, `_poll`): up to 16 records of one program. On SDL_GPU they compile on a low-priority worker
(`gfx_work_submit_low`: a second queue the shader pool takes only when the normal one is empty, at most half the workers, at
`SDL_THREAD_PRIORITY_LOW`), then every pipeline state a match draws the records in is created once and released
(`gfx_pipeline_build_once`). Nothing is kept in the process: the SPIR-V is in the import cache, MSL's compile in the system's Metal
cache, and Vulkan and D3D12 pipelines in the drivers' caches. On GL a program is linked on `glcompile`'s thread and dropped (its binary
kept), only where a later run finds it again (`glc_keeps_builds`: our binaries, or Mesa's own disk cache), so not on macOS.
`mesh_programs_identity()` names what a build is good for: the record version, the mesh shader's source, the chain's versions, and the
device's renderer (SDL_GPU) or the GL driver string and `GLC_VERSION`.

**The job** (`app/shaderjob.c`): reads every game's sets at start, groups the records by program, orders them (the shared set, then
default costumes, competitive stages, other costumes, other stages; a fighter the select screen rests on first), and keeps up to four
warm-aheads in flight while no match loads or runs. What was built is a "done" set of record hashes (kind "shaderjob", one entry per
identity), saved every 20 s and at exit. At start a thread bounds the compiled caches (oldest first: SPIR-V 384 MB, GL binaries
256 MB, DXBC 256 MB) and deletes other identities' done sets. `SM_SHADER_JOB=0` turns it off; `--headless` and `--screenshot` runs
read its progress only unless `SM_SHADER_JOB=1`.

**GL's compile thread** (`render/glcompile.c`): `gfx_gl.c` makes a second context sharing the main one's objects, current on a
hidden 1x1 window; `mesh_gl.c`'s specialised programs and the uber program link there (`glc_submit`, `glc_poll`; the main thread
installs a finished program). With `GL_NUM_PROGRAM_BINARY_FORMATS` > 0 each program's binary is kept (kind "glbin", keyed by the
prelude, both sources and "GL_VENDOR | GL_RENDERER | GL_VERSION"); a binary the driver rejects is linked again and replaced. It is off
on macOS (its GL holds the share group's lock through a link) unless `SM_GL_COMPILE_THREAD=1`; `SM_GL_COMPILE_THREAD=0` turns it off
elsewhere, `SM_GL_BINARY=0` the binaries. Where it is off, a specialised program is linked by the main thread's trickle
(`MESH_TRICKLE_NS`, one per 250 ms in a match) with the uber program drawing meanwhile.

## Nothing compiles in a frame of a match

What a match, its results and the victory screen meet that isn't built yet, and what is drawn meanwhile:

* **Mesh programs** (`mesh_gpu.c`): a specialised program missing at draw time is compiled on the shader pool and the draw uses the
  uber program (the same picture at a higher cost); a draw whose uber pipeline state isn't built yet is skipped (counted in
  `nskipped`, each missing program logged once as `gfx: pipeline miss mesh <hash>`) and its pipeline queued on the workers.
* **The bloom** (`app/postfx.c`): its programs and pipelines build on the shader workers from the app's start (`postfx_prewarm`). Until
  they are ready the scene is drawn straight to the screen without the bloom and the grade. `postfx: the bloom's programs ready
  (N ms ...)` logs when. A `--screenshot` run waits for them (`postfx_set_sync`). The MLG rim light's program is built the same way
  the first time it is asked for.
* **Effects** (`vfx_gpu.c`): programs compile at init; an op whose pipeline state is missing is skipped (`skip_pipeline`) and built on
  the workers, except the scene copy's linear conversions (`lin >= 2`), which are built at once because half a conversion would leave
  the scene decoded.

`app/hangwatch.h` samples and logs the main thread's stack when a frame passes 100 ms, to catch any compile that slips into a frame
(`research/perf/hitch_loads.md`).
