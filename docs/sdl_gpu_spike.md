# SDL_GPU spike: results

The spike (`tools/gpuspike/`, self-contained programs) measured whether SDL_GPU could carry the renderer, on Metal with an Apple M4 Pro,
SDL 3.4.10, glslang 16.2 and SPIRV-Tools, headless. Times are single wall-clock runs that repeated within about 5%. The design that
followed is `docs/sdl_gpu_port.md`.

## Headline

* SDL_GPU on Metal works without a window, renders to offscreen RGBA8/16F/32F + D32F targets, and reads back 2560x1440 in
  1.3 / 2.4 / 4.8 ms. It needs `SDL_Init(VIDEO)` with the cocoa driver (Q1).
* The whole chain works on the engine's real GLSL: GLSL -> SPIR-V (glslang C API, in process) -> MSL (SPIRV-Cross) ->
  `SDL_CreateGPUShader` -> `SDL_CreateGPUGraphicsPipeline`, after a mechanical rewrite (loose uniforms to a std140 block, set/binding
  and location decorations). No GLSL feature the engine uses blocked.
* The front end is cheap (about 15 ms for the biggest TEV program); Metal's own compile is the cost: about 145 ms for the library
  plus 10 to 35 ms per pipeline, cold. Warm (Metal's system shader cache, which survives restarts) a key costs 0.1 to 0.2 ms.
* Pipeline and shader creation is thread safe on Metal and does not stutter a main thread that keeps rendering (0 frames over
  16.7 ms in more than 2,000; 8 workers scale 5.7x). A new pipeline has no hidden first-use compile (first draw 0.3 to 0.8 ms).
* Every state the engine uses was drawn and read back and matches GL semantics, with the differences in Q6.
* Dear ImGui's `imgui_impl_sdlgpu3` renders offscreen unchanged.

## Measured numbers

| What | Number |
|---|---|
| Readback 2560x1440 RGBA8 / RGBA16F / RGBA32F | 1.26 / 2.43 / 4.76 ms |
| Depth formats on Metal / M4 | D16, D32F, D32F_S8 only (no D24) |
| glslang first use / Metal compiler first use | about 42 ms / about 110 ms, once per process |
| TEV fragment, GLSL -> SPIR-V -> MSL | 12 to 17 ms (SPIR-V 89 to 126 KB unoptimised, MSL 57 to 80 KB) |
| TEV `SDL_CreateGPUShader` / pipeline, cold | 135 to 152 ms / 10 to 35 ms |
| Another blend/depth/cull/bias state on the same shaders, cold | 8 to 10 ms |
| TEV key with MSL from our cache and Metal's cache warm | about 0.2 ms |
| Uber (no SPEC) fragment, cold | library 186 ms, pipeline 180 ms |
| spirv-opt `-O` on the TEV fragment | 22 to 94 ms; SPIR-V 126 -> 14 KB, MSL 80 -> 11 KB, Metal library 160 -> 52 ms |
| 8 distinct TEV pipelines on 1 / 2 / 4 / 8 workers | 1,234 / 650 / 390 / 205-229 ms |
| HLSL route: TEV fragment SPIR-V -> HLSL / DXC to SPIR-V | 7 ms / 203 ms |
| Push uniform data, 1.5 KB block | 0.7 us per draw |
| ImGui sdlgpu3 first frame / later | 40 ms / 0.1 to 0.4 ms |
| Mesh uniform blocks (std140) | vertex 1,152 B, fragment 1,520 B |

## Q1. Device and headless

* `SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL | METALLIB, ...)` needs an initialised video subsystem AND a video driver with
  `Metal_CreateView`, which only cocoa has: `SDL_VIDEO_DRIVER=dummy` and `offscreen` fail with "No supported SDL_GPU backend found".
  With `SDL_HINT_MAC_BACKGROUND_APP=1` cocoa init creates no window, no Dock icon and takes no focus.
* Targets RGBA8, RGBA16F, RGBA32F, RG16F, R32F, RGB10A2 and RGBA8_SRGB all give `COLOR_TARGET | SAMPLER`. Depth is D16, D32F or
  D32F_S8 only; D24 and D24S8 are not supported on Apple Silicon, so the engine uses D32F (it uses no stencil).
* Clear values and HDR survive exactly. Readback is `SDL_DownloadFromGPUTexture` in a copy pass into a download transfer buffer, a
  fence wait, then a map; unified memory makes it close to a memcpy.

## Q2. Shader chain in process

Steps: `glslang_*` C API -> SPIR-V; `SDL_ShaderCross_ReflectGraphicsSPIRV` (sampler / storage / uniform counts for the
`SDL_GPUShaderCreateInfo`); `SDL_ShaderCross_TranspileMSLFromSPIRV` (SPIRV-Cross); `SDL_CreateGPUShader` with MSL, entry point
`main0` (SPIRV-Cross renames `main`). glslang's C API quirk: `glslang_shader_parse` compiles the PREPROCESSED text, so
`glslang_shader_preprocess` must be called first or the link fails with "Missing entry point".

GLSL against HLSL for the existing sources: glslang takes the engine's GLSL bodies as they are plus a mechanical rewrite, reaches
SPIR-V in 8 ms and is a 2.4 MB library; HLSL through DXC would need every body and `mesh_gl.c`'s generator rewritten in HLSL, takes
203 ms and is a 28 MB library. HLSL's one advantage, DXC's optimisation, is available from SPIRV-Tools `-O` at half the time. So:
GLSL, not HLSL.

## Q3. A real generated TEV program

The assembled fragment source of the generated mesh programs (`#define SPEC` header, the `const ivec4 u_sc[12]` tables, the
`SPEC_STAGES` macro, then the shared body) was dumped from a Brawl match and put through the chain. All six programs tried compile and
create pipelines (front end 12 to 17 ms, library 135 to 152 ms cold, pipeline 10 to 35 ms).

The Vulkan dialect rewrite (`gfx_dialect`, applied to the PREPROCESSED text, 0.04 ms): `#version 450` plus the `VERTEX` / `FRAGMENT`
define as the prelude; every loose `uniform <type> a, b[8];` becomes a member of one `layout(std140, set = 1|3, binding = 0)
uniform Params {...}` block per stage (set 1 vertex, 3 fragment); `uniform sampler*` gets `layout(set = 0|2, binding = n)`; every
`in`/`out` gets `layout(location = n)` (`flat` and multi-name declarations are split); `gl_VertexID` becomes `gl_VertexIndex`.
Nothing else was needed: ivec4 uniform arrays (16 B per element in std140), ivec constant tables, dynamic indexing, `discard`,
`dFdx/dFdy`, `texelFetch`, `textureSize`, `mat3(mat4)` and `sampler3D` (the grade LUT) all compile. The other two-stage GLSL bodies of
the engine (ui_render, ddraw, vfx, imgarray, mesh image, text, css image and portraits, baked-art downsample, bg scene) compile through
the same chain.

Unoptimised SPIR-V keeps every declared sampler binding (12 for the TEV program), so every slot must be bound (a dummy texture).
After `spirv-opt -O` it is 1 to 4, sparse, so the slot a texture binds to is its SPIR-V `binding`, not its index among the survivors.

## Q4. Pipelines on threads

* Eight distinct TEV pipelines on the main thread take 1.2 to 1.35 s: a 150 to 200 ms stall each, never on the render thread.
* Thread safety is undocumented; the Metal driver takes no lock and only calls thread-safe `MTLDevice` factory methods (command buffers
  are thread-affine). Tested with 1, 2, 4 and 8 threads while the main thread renders and submits: no crash, all pipelines valid.
* Scaling is 1x / 1.9x / 3.2x / 5.7x for 1 / 2 / 4 / 8 threads. Main-thread frames stay at p99 1.4 to 1.7 ms while workers build;
  contention would show only if the workers took every core, so leave two free.
* A pipeline made on another thread draws at once; pre-warming with a draw on the worker changed nothing on Metal.

## Q5. Caching

* SDL_GPU exposes no pipeline cache or binary archive. It accepts METALLIB shaders, but producing one needs the Metal toolchain, which
  end users won't have, and there is no in-process MSL -> metallib API.
* Metal keeps a system on-disk shader cache keyed by the MSL source: a second process gets the same shader in 0.04 ms (was 145) and
  the pipeline in 0.07 to 0.15 ms (was 10 to 35). It is per user, can be purged, and any change to the MSL bytes misses it, so our
  cache key must include the transpiler version.
* So cache our own artifact next to the import cache. Optimised SPIR-V is 10 to 14 KB against 57 to 80 KB of unoptimised MSL, is
  portable to the other backends, and turns into MSL in about 1 ms.

## Q6. State and features (all verified by drawing and reading back)

| Engine use (GL) | SDL_GPU | Result |
|---|---|---|
| blend factors and ops (incl. constant colour, REVERSE_SUBTRACT) | `SDL_GPUColorTargetBlendState`, baked into the pipeline | all 13 x 12 factors and 5 ops match |
| depth test / write / func | in the pipeline | match; a draw with the test off does not write depth (as GL) |
| `glPolygonOffset(-1, -2)` | `enable_depth_bias` and factors in the pipeline | decal passes where no offset fails. The constant unit is 1 ulp of D32F at that depth: GL's 24-bit unit near z 0.5..1, smaller near z 0.1 |
| `glFrontFace`, `glCullFace` | `cull_mode`, `front_face` in the pipeline | 12 of 12 combinations match, winding judged in NDC with +y up |
| `glScissor`, `glViewport` | `SDL_SetGPUScissor`, `SDL_SetGPUViewport` (dynamic) | exact; origin is TOP-left, so GL's bottom-left needs `y_gpu = H - y - h` |
| sampler filter / wrap | separate `SDL_GPUSampler` objects bound with the texture each draw; cache by create-info | all match. No CLAMP_TO_BORDER (unused); `mip_lod_bias` is a no-op on Metal |
| uniforms incl. `ivec4 u_sc[12]` | `SDL_Push*UniformData`, std140 | correct (arrays of vec3/float have 16 B stride). Max 32,768 B per push; larger overruns SDL's pool slot and segfaults |
| bone palette (RGBA32F texture, `texelFetch`) | works as is; a vertex storage buffer also works | both read correctly |
| vertex formats | FLOAT1-4, UBYTE4_NORM, BYTE4, USHORT2/4, HALF2/4... (no single USHORT / UBYTE) | correct |
| R8, BC3, BC7, ASTC, 2D arrays, 3D RGBA8, float targets | all supported; MSAA 1/2/4 yes, 8 no | n/a |
| timer queries (`gpuprof`) | none in SDL_GPU | CPU timing and fences only |
| `glMapBufferRange`, `glFenceSync` | transfer buffers (uploads in copy passes outside render passes); `SDL_SubmitGPUCommandBufferAndAcquireFence` | work |

Conventions that differ from GL:

* Clip-space z is 0..1 (D3D/Metal), GL's is -1..1. A GL projection works if the vertex prelude does
  `gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5`, which reproduces GL's window-space depth exactly.
* Framebuffer and texture origin is top-left for render targets, viewport, scissor and readback. A texture uploaded first-row-first
  samples as in GL, but a RENDER TARGET sampled later has v = 0 at the top where GL's has it at the bottom: flip the render (clip y
  and the front face) for passes whose target is sampled later. Bottom-up readback code loses its flip.
* NDC y is up on all SDL_GPU backends.
* State baked into pipelines: blend, depth test/write/func, cull/front face, fill mode, depth bias, vertex layout, target formats,
  topology. Dynamic: viewport, scissor, blend constants, stencil reference. A pipeline is therefore (program key x blend x depth x
  cull x bias x target-format set), and a new variant on existing shaders costs 8 to 10 ms cold.

## Q7. Dear ImGui

`imgui_impl_sdlgpu3.cpp` compiles against SDL 3.4.10 unchanged and renders into an offscreen RGBA8 target with no platform backend.

* `ImGui_ImplSDLGPU3_PrepareDrawData(draw_data, command_buffer)` must run BEFORE `SDL_BeginGPURenderPass`: it records the vertex /
  index and font-atlas uploads as copy passes, which cannot nest in a render pass.
* Its pipeline is created lazily with no depth attachment. Drawing into a pass with a depth target works on Metal but is a format
  mismatch that Vulkan and D3D12 reject: draw the UI in its own colour-only pass, or pass a custom pipeline.
* On macOS it uses its embedded MSL when the device has `SDL_GPU_SHADERFORMAT_MSL`: create our device with MSL.

## Q8. Blockers and surprises

1. **Video driver**: SDL_GPU on Metal needs cocoa video init even headless (Q1); `MAC_BACKGROUND_APP` keeps it silent.
2. **SDL_shadercross links Homebrew's libSDL3**, a second SDL image: build shadercross against our SDL, or link SPIRV-Cross directly.
3. **glslang must be vendored**: in process it needs libglslang (2.4 MB) + default-resource-limits, and SPIRV-Tools-opt (3.4 MB) for
   the optimiser.
4. **glslang C API**: call `glslang_shader_preprocess` before parse (Q2); `disable_optimizer` is inert.
5. **Uniform push over 32,768 B crashes** (SDL 3.4.10 Metal memcpy past the pool slot: SIGSEGV at 65,536 B). The engine's blocks are
   1.2 to 1.5 KB; keep a hard assert.
6. **Storage-buffer binding numbers continue after the samplers** in set 0 (vertex) and set 2 (fragment): a storage buffer after one
   sampler is `binding = 1`; getting it wrong produces invalid MSL (`[[buffer(4294967295)]]`) and a failed `SDL_CreateGPUShader`.
7. **Unoptimised SPIR-V keeps every declared sampler**, and the survivors after `-O` are sparse: keep a slot table per program (Q3).
8. `mip_lod_bias` is a no-op on Metal; no D24; no timer queries; no pipeline-cache API; RGB8 and CLAMP_TO_BORDER are absent (unused).
9. The depth-bias constant factor scales with the exponent of the depth value (D32F), so a decal offset tuned near z 0.9 is 8x smaller
   near z 0.1: fine for perspective depth, which sits near 1; reverse-Z would change it.
10. The Metal compile of the uber program is the heaviest thing seen (library 186 ms + pipeline 180 ms cold): build it once at start-up
    on a worker, never lazily.
11. `SDL_CreateGPUShader` with MSL compiles with default options (fast-math etc. cannot be set), so screenshots between GL and GPU
    differ by small float differences. The sim does not use the GPU, so determinism is not at stake.

## Recommended shader pipeline for the project

1. **Language**: keep GLSL with the engine's one-body `VERTEX`/`FRAGMENT` convention, and run the small dialect rewrite (`gfx_dialect`,
   about 120 lines, 0.04 ms) on the Vulkan path only, so one text feeds both backends. Not HLSL.
2. **Compilers**: in process, linked into the app (the late-key path needs them at run time): glslang -> SPIR-V; SPIRV-Tools `-O` off
   the frame path (30 to 100 ms; it makes the SPIR-V 9x smaller and the Metal compile about 90 ms cheaper); SPIRV-Cross -> MSL
   (1 ms optimised) or HLSL. No CLI processes.
3. **What is cached where**: in the import cache, one file per program key holding the optimised SPIR-V (10 to 14 KB) and the
   reflected resource info (sampler slots, uniform block size and offsets). Key = hash of (specialised GLSL text, dialect-rewrite
   version, glslang + SPIRV-Tools + SPIRV-Cross versions, stage). The MSL is derived on load (1 ms) and handed to Metal, whose own
   cache then makes shader + pipeline about 0.2 ms a key from the second launch. The keys a model needs are warmed ahead on worker threads.
4. **A late key** (a material not built ahead): the mesh path draws with the uber program (built at start-up on a worker), logs
   `pipeline miss <key>` and queues the key on the worker pool (GLSL -> SPIR-V -> opt -> MSL -> shader -> pipeline, about 100 to
   200 ms on a worker), published to the registry and picked up the next frame. Use N-2 workers; one job per key; dedupe in-flight keys.
5. **Registry**: pipeline key = (program key, blend state, depth state, cull/front, bias on/off, target format set); programs share
   `SDL_GPUShader` pairs (the vertex shader once). A state variant on existing shaders is 8 to 10 ms cold, so create the few states
   the engine really uses (a handful of blend modes, 2-3 depth modes) for every program ahead of time, not on demand.
6. **Uniforms**: one std140 block per stage pushed with `SDL_Push*UniformData`; compute offsets from SPIRV-Cross reflection once at
   program creation rather than hard-coding. Bones: the RGBA32F texture.

## Remaining risks

* Metal's system cache is outside our control: a purge makes the next launch cold again, so the warm-up must be interruptible.
* Sparse sampler bindings after `-O` against `SDL_GPUShaderCreateInfo.num_samplers`: bind every slot up to the highest binding.
* Render-target orientation and the clip-space convention touch every pass; they are decided once in `gfx` (a flip flag per target),
  not per call site.
* D32F instead of D24S8 costs a little memory and bandwidth.
* No timer queries: profiling is CPU and fence based, or Metal's own tools.
