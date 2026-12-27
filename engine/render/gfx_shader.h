// gfx_shader.h — GLSL to SDL_GPU shaders (gpu backend only; compiled with SM_GPU). docs/sdl_gpu_spike.md "Recommended
// shader pipeline" is the design; this is it.
//
//   body (the engine's one-source GLSL: #ifdef VERTEX / FRAGMENT, loose uniforms; the GL prelude convention)
//     -> glslang preprocess (VERTEX or FRAGMENT defined)               [in process, glslang C API]
//     -> gfx_dialect_rewrite (uniform block, sets/bindings, locations)  [gfx_dialect.c]
//     -> glslang parse + SPIR-V                                         [with names, for reflection]
//     -> SPIRV-Tools -O (optional; gfx_spvopt.cpp)
//     -> reflection (samplers, uniform block members) via SPIRV-Cross
//     -> MSL via SPIRV-Cross (Metal) / SPIR-V as is (Vulkan) / SEAM for DXIL
//     -> SDL_CreateGPUShader
// The SPIR-V (optimised or not) and the reflection are cached on disk (sm_cache.h, game "gpu", kind "spv"), keyed by the
// hash of (source, defines, stage, optimiser on/off, GFX_DIALECT_VERSION, GFX_SHADER_VERSION, glslang and SPIRV-Cross
// versions). The MSL is derived again on every load (about 1 ms optimised): Metal then finds it in its own system
// shader cache and SDL_CreateGPUShader takes 0.04 ms instead of 145.
//
// Threads. gfx_shader_compile may be called from any thread; gfx_shader_compile_async runs the whole chain, SDL_CreateGPUShader
// included, on a worker (the Metal driver's shader and pipeline creation is thread safe: spike Q4), so nothing needs to
// compile inside a frame. The handle is polled from the main thread.
#pragma once
#ifdef SM_GPU
#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_gpu.h>

#include "sm_types.h"

// Bump when this module's output changes for the same input (reflection layout, MSL binding scheme ...).
#define GFX_SHADER_VERSION 1

#define GFX_SHADER_MAX_SAMPLERS 16
#define GFX_SHADER_MAX_UNIFORMS 96
#define GFX_SHADER_NAME 48

typedef enum GfxStage {
    GFX_STAGE_VERTEX,
    GFX_STAGE_FRAGMENT,
    GFX_STAGE_COUNT,
} GfxStage;

typedef struct GfxSamplerSlot {
    char name[GFX_SHADER_NAME];
    u32 binding;   // the slot to pass to SDL_BindGPUVertexSamplers / SDL_BindGPUFragmentSamplers
    bool used;     // the compiled code reads it. Unoptimised SPIR-V keeps every declared sampler; the optimiser drops the
                   // unused ones, which leaves the survivors' bindings sparse: always bind by this table, never by index
} GfxSamplerSlot;

typedef struct GfxUniformMember {
    char name[GFX_SHADER_NAME];
    u32 offset, size;   // bytes in the stage's std140 block (arrays take a 16-byte stride per element of vec3/float/int)
} GfxUniformMember;

typedef struct GfxStageInfo {
    u32 num_samplers;        // SDL_GPUShaderCreateInfo.num_samplers: the highest used binding + 1
    u32 num_uniform_buffers; // 0 or 1: the stage's block, pushed with SDL_Push{Vertex,Fragment}UniformData(cb, 0, ...)
    u32 uniform_size;        // the block's size; SDL's push limit is 32768 (docs/sdl_gpu_spike.md Q8.5): asserted below it
    u32 nsamplers;
    GfxSamplerSlot samplers[GFX_SHADER_MAX_SAMPLERS];
    u32 nuniforms;
    GfxUniformMember uniforms[GFX_SHADER_MAX_UNIFORMS];
} GfxStageInfo;

// A vertex + fragment shader pair from one body. Owned by the caller: gfx_program_destroy.
typedef struct GfxProgram {
    SDL_GPUShader *shader[GFX_STAGE_COUNT];
    GfxStageInfo info[GFX_STAGE_COUNT];
    char what[GFX_SHADER_NAME];   // the caller's label (logs, the pipeline-miss line)
    u64 key;                      // hash of the source + defines + options: pipelines key on it
    bool optimized;
    bool cache_hit[GFX_STAGE_COUNT];   // the SPIR-V + reflection came from the disk cache
    f64 front_ms;    // source (or cache) -> SPIR-V + reflection, both stages, before the driver
    f64 msl_ms;      // SPIR-V -> MSL (Metal), or -> HLSL -> DXBC (D3D12: SPIRV-Cross and d3dcompiler), both stages; 0 on Vulkan
    f64 create_ms;   // SDL_CreateGPUShader, both stages (Metal's own compile)
    SDL_AtomicInt refs;   // the owner's 1 + a pipeline build queued on a worker holds one: the shaders outlive the owner's destroy
} GfxProgram;

typedef enum GfxOptMode {
    GFX_OPT_DEFAULT,   // gfx_shader_optimize_default()
    GFX_OPT_OFF,
    GFX_OPT_ON,
} GfxOptMode;

typedef struct GfxShaderDesc {
    const char *source;     // the body, without #version; both stages in it, split by #ifdef VERTEX / FRAGMENT
    const char *defines;    // text put before the body (e.g. "#define SPEC 1\n"); NULL for none
    const char *what;       // a label for logs
    GfxOptMode opt;
} GfxShaderDesc;

// Whether SPIRV-Tools -O runs by default: $SM_GFX_SPVOPT=0|1, else this build's default (see gfx_shader.c).
bool gfx_shader_optimize_default(void);

// What a program's code depends on besides its source: the dialect's and this module's versions, glslang's and SPIRV-Cross's,
// the optimiser's default (the shader job's "built here" keys).
u64 gfx_shader_chain_version(void);

// Compile on the calling thread. False (logged) on any failure.
bool gfx_shader_compile(SDL_GPUDevice *dev, const GfxShaderDesc *d, GfxProgram **out);

// Compile on a worker thread. The desc's strings are copied. Poll from the main thread: 0 pending, 1 done (*out is the
// program, now the caller's), -1 failed (logged). A finished job is freed by the poll that reports it.
typedef struct GfxShaderJob GfxShaderJob;
GfxShaderJob *gfx_shader_compile_async(SDL_GPUDevice *dev, const GfxShaderDesc *d);
int gfx_shader_job_poll(GfxShaderJob *j, GfxProgram **out);

void gfx_program_destroy(SDL_GPUDevice *dev, GfxProgram *p);   // drops the owner's hold; freed when no queued build holds it
void gfx_program_retain(const GfxProgram *p);                   // a queued pipeline build's hold (gfx_pipeline.c)
// A sampler's slot in a stage, or -1 when the program has no such sampler (or the compiler dropped it as unused).
int gfx_program_sampler(const GfxProgram *p, GfxStage s, const char *name);
// A uniform block member by name, NULL if absent.
const GfxUniformMember *gfx_program_uniform(const GfxProgram *p, GfxStage s, const char *name);

// The worker pool (N = cores - 2, 1..8; $SM_GFX_WORKERS): also used by the pipeline registry. fn runs once on a worker.
typedef void (*GfxWorkFn)(void *arg);
void gfx_work_submit(GfxWorkFn fn, void *arg);
// The same at low priority (the shader job's builds ahead): a worker takes one only when no gfx_work_submit work waits, at most half the
// workers (at least one) run such work at once, each at the thread's low priority. A match's or a hover's builds never queue behind one.
void gfx_work_submit_low(GfxWorkFn fn, void *arg);
// Stop the workers (after their queued work) and release glslang. Call before the device is destroyed.
void gfx_shader_shutdown(void);

// SEAM: other platforms. On D3D12 SDL_ShaderCross (SPIR-V -> DXIL, or SPIR-V -> HLSL -> DXC) goes where gfx_shader.c
// converts the SPIR-V into SDL_GPUShaderCreateInfo code (function `make_shader`); on Vulkan the SPIR-V is passed as is
// (implemented, untested). It is NOT used on macOS: SDL_ShaderCross links Homebrew's libSDL3, a second SDL image.
#endif
