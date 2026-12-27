# gpuspike: SDL_GPU phase-0 spike

Self-contained C programs (no CMake, no engine code) that measure the SDL_GPU port's risks on Metal. Results and
conclusions: `docs/sdl_gpu_spike.md`. Design: `docs/sdl_gpu_port.md`.

    tools/gpuspike/build.sh            # -> /tmp/smashengine/gpuspike/bin  (OUT=... to change)

Needs: SDL 3.4.10, SDL_shadercross built (its dylib is copied and repointed at our SDL: it links Homebrew's), glslang and
SPIRV-Tools, and Dear ImGui 1.92.5. `build.sh` lists the locations it expects.

Everything is headless (cocoa video init as an accessory app, never a window; use `SDL_AUDIO_DRIVER=dummy`).

| program | question | what it does |
|---|---|---|
| `basic` | Q1 | device, formats, offscreen RGBA8/16F/32F + depth, clear, readback timing |
| `chain <dumpdir> <cachedir>` | Q2, Q3, Q5 | GLSL -> SPIR-V -> MSL -> shader -> pipeline for a trivial quad, the uber program and the dumped TEV fragments, each step timed; writes/reads the MSL cache in `<cachedir>` |
| `chain srcs <dir>` | Q3 | every extracted engine GLSL body (`extract_glsl.py <engine dir> <out dir>`) through the chain, no pipeline |
| `pipes <cachedir>` | Q4 | 8 pipelines on the main thread vs worker threads while the main thread renders; first-use cost |
| `state [test]` | Q6 | blend, depth, depth bias, cull, orientation, scissor, samplers, std140, vertex formats, storage buffer, formats |
| `imgui_spike [out.ppm]` | Q7 | imgui_impl_sdlgpu3 into an offscreen target |

`chain` / `pipes` environment: `SPK_NONCE=n` perturbs the MSL so Metal's on-disk shader cache cannot hit (new n = cold, same n again =
warm); `SPK_OPT=1` runs SPIRV-Tools `-O` (`spvopt.cpp`); `SPK_ONLY=name`; `SPK_HLSL=1` times SPIR-V -> HLSL -> DXC; `SPK_WORKERS=1|2|4|8`;
`SPK_MSLVER`; `SPK_CULL=1`.

`common.h` holds the reusable parts: `spk_dialect` (the GL-style source -> Vulkan GLSL rewrite, run on glslang's preprocessed text),
`spk_glsl_to_spv`, `spk_spv_to_msl`, `spk_msl_shader`, `spk_readback`.

## The input dumps (not committed)

`chain` reads dumped fragment sources: `<dumpdir>/kGLSL.glsl` (the vertex/fallback body) and `fs_NN.glsl` (a specialised fragment source:
`#define SPEC 1`, the `const ivec4 u_sc[12]` tables, `SPEC_STAGES`, then kGLSL), as `mesh_gl.c`'s `prog_compile` assembles them. They
are produced by a temporary local patch that writes `src` to files there; no such hook exists in the engine. `chain` reads
`fs_00,02,03,04,05,07`.
