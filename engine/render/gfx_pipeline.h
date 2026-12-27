// gfx_pipeline.h — graphics pipelines for the gpu backend: the state the renderers set (GfxState), a mapping from the
// GL / GX names the engine's materials use, and a hash-keyed registry that builds pipelines off the render thread.
// Compiled only with SM_GPU.
//
// SDL_GPU bakes blend, depth, cull, bias, vertex layout and target formats into the pipeline
// (docs/sdl_gpu_spike.md Q6): a pipeline is (program x vertex layout x GfxState). Making one costs 8 to 35 ms cold on Metal
// (0.1 ms when Metal's own cache is warm), so it is never done inside a frame:
//   * gfx_pipeline_get   returns the pipeline if it is built; otherwise it queues the build on the worker pool
//                        (gfx_shader.h), logs "gfx: pipeline miss <what>" once, calls the miss hook, and returns NULL: the
//                        caller draws a fallback or skips the draw this frame.
//   * gfx_pipeline_get_sync   builds on the calling thread when absent (start-up, tests, a bake), logging the same line
//                        with the time it stalled.
// A miss is also reported through gfx_set_miss_hook (gfx.h): how the app's stutter log hears about it.
#pragma once
#ifdef SM_GPU
#include <SDL3/SDL_gpu.h>

#include "gfx_shader.h"

// GL / GX names -> these (the mapping functions below take the GL enums' numbers, so no GL header is needed).
typedef enum GfxBlendFactor {
    GFX_BF_ZERO,
    GFX_BF_ONE,
    GFX_BF_SRC_COLOR,
    GFX_BF_ONE_MINUS_SRC_COLOR,
    GFX_BF_DST_COLOR,
    GFX_BF_ONE_MINUS_DST_COLOR,
    GFX_BF_SRC_ALPHA,
    GFX_BF_ONE_MINUS_SRC_ALPHA,
    GFX_BF_DST_ALPHA,
    GFX_BF_ONE_MINUS_DST_ALPHA,
    GFX_BF_CONSTANT_COLOR,
    GFX_BF_ONE_MINUS_CONSTANT_COLOR,
    GFX_BF_SRC_ALPHA_SATURATE,
} GfxBlendFactor;

typedef enum GfxBlendOp {
    GFX_BO_ADD,
    GFX_BO_SUBTRACT,           // src - dst
    GFX_BO_REVERSE_SUBTRACT,   // dst - src
    GFX_BO_MIN,
    GFX_BO_MAX,
} GfxBlendOp;

typedef enum GfxCompare {
    GFX_CMP_NEVER,
    GFX_CMP_LESS,
    GFX_CMP_EQUAL,
    GFX_CMP_LEQUAL,
    GFX_CMP_GREATER,
    GFX_CMP_NOTEQUAL,
    GFX_CMP_GEQUAL,
    GFX_CMP_ALWAYS,
} GfxCompare;

typedef enum GfxCull { GFX_CULL_NONE, GFX_CULL_FRONT, GFX_CULL_BACK } GfxCull;
typedef enum GfxFront { GFX_FRONT_CCW, GFX_FRONT_CW } GfxFront;
typedef enum GfxPrim { GFX_PRIM_TRIANGLES, GFX_PRIM_TRIANGLE_STRIP, GFX_PRIM_LINES, GFX_PRIM_LINE_STRIP, GFX_PRIM_POINTS } GfxPrim;

GfxBlendFactor gfx_blend_factor_from_gl(u32 gl_enum);   // GL_ONE_MINUS_SRC_ALPHA ...; CONSTANT_ALPHA has no SDL_GPU form (maps to CONSTANT_COLOR)
GfxBlendOp gfx_blend_op_from_gl(u32 gl_enum);           // GL_FUNC_ADD ...
GfxCompare gfx_compare_from_gl(u32 gl_enum);            // GL_LEQUAL ...
// GX_BL_* (0 ZERO, 1 ONE, 2 SRCCLR/DSTCLR, 3 INV, 4 SRCALPHA, 5 INVSRCALPHA, 6 DSTALPHA, 7 INVDSTALPHA): in the source
// position value 2 means the DESTINATION colour, in the destination position the SOURCE colour.
GfxBlendFactor gfx_blend_factor_from_gx(u32 gx_factor, bool is_src);

typedef struct GfxState {
    bool depth_test, depth_write;
    GfxCompare depth_func;
    GfxCull cull;
    GfxFront front;
    bool blend;
    GfxBlendFactor src_color, dst_color, src_alpha, dst_alpha;
    GfxBlendOp color_op, alpha_op;
    u8 color_mask;                  // bit 0 R .. bit 3 A; 0 means all four
    bool depth_bias;                // glPolygonOffset(slope, constant): both fields below (constant in units of the depth format's resolution)
    f32 bias_constant, bias_slope, bias_clamp;
    GfxPrim prim;
    SDL_GPUTextureFormat color_format;   // the pass's colour target (gfx_gpu_screen_format / gfx_gpu_target_format); INVALID: none
    SDL_GPUTextureFormat depth_format;   // gfx_gpu_depth_format(), or INVALID for a pass without depth
} GfxState;

// Opaque draw to the screen of triangles: no blend, no depth, no cull. Callers set what differs.
GfxState gfx_state_default(SDL_GPUTextureFormat color_format);

#define GFX_MAX_VERTEX_BUFFERS 4
#define GFX_MAX_VERTEX_ATTRS 16
typedef struct GfxVertexLayout {
    u32 nbuffers;
    struct {
        u32 pitch;
        bool instanced;
    } buffer[GFX_MAX_VERTEX_BUFFERS];
    u32 nattrs;
    struct {
        u32 location, buffer, offset;
        SDL_GPUVertexElementFormat format;
    } attr[GFX_MAX_VERTEX_ATTRS];
} GfxVertexLayout;

typedef struct GfxPipelineCache GfxPipelineCache;
GfxPipelineCache *gfx_pipeline_cache_create(SDL_GPUDevice *dev);
// Waits for builds in flight, then releases every pipeline.
void gfx_pipeline_cache_destroy(GfxPipelineCache *c);

// `prog` must stay alive until the pipeline is built (a pending build holds its shaders); `layout` NULL: no vertex buffers.
SDL_GPUGraphicsPipeline *gfx_pipeline_get(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *layout, const GfxState *st);
SDL_GPUGraphicsPipeline *gfx_pipeline_get_sync(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *layout, const GfxState *st);
u32 gfx_pipeline_cache_pending(GfxPipelineCache *c);   // builds queued or running
u32 gfx_pipeline_cache_count(GfxPipelineCache *c);     // pipelines built

// Phase 4: the mesh renderer's pre-building. prewarm queues the build on the worker pool WITHOUT the miss line (a build planned ahead is not a
// miss; returns the pipeline when it is already built). peek never queues: the built pipeline or NULL.
SDL_GPUGraphicsPipeline *gfx_pipeline_prewarm(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st);
// The same, built on the calling thread (start-up: no miss line).
SDL_GPUGraphicsPipeline *gfx_pipeline_prewarm_sync(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st);
// Made and released at once, on the calling thread, outside any registry (the shader job: the driver's own pipeline cache keeps what it
// compiled, so the next run's make is a hit). True when it was made; *ms its time.
bool gfx_pipeline_build_once(SDL_GPUDevice *dev, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st, f64 *ms);
SDL_GPUGraphicsPipeline *gfx_pipeline_peek(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st);

#endif
