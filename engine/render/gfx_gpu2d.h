// gfx_gpu2d.h — what the gpu backend's 2D renderers share (ui_render_gpu.c, ddraw_gpu.c, imgarray_gpu.c, text_gpu.c): compiling a
// shared GLSL body for GL clip space, the small fixed set of blend states, a pipeline for "the pass that is open", and
// filling the std140 blocks by reflected name. Compiled only with SM_GPU. docs/sdl_gpu_port.md "Phase 2a".
//
// Pipelines are created ahead (gpu2d_warm, synchronously, at the renderer's init: the registry's cache and Metal's make that
// cheap after the first run) for the screen's format with and without a depth attachment; gpu2d_pipeline in a frame only
// LOOKS UP (gfx_pipeline_get: a miss queues the build, logs "gfx: pipeline miss" and returns NULL: skip the draw).
#pragma once
#ifdef SM_GPU
#include "gfx_gpu.h"
#include "gfx_pipeline.h"

typedef enum Gpu2DBlend {
    G2D_ALPHA,      // straight alpha over: (SRC_ALPHA, ONE_MINUS_SRC_ALPHA; alpha: ONE, ONE_MINUS_SRC_ALPHA) as gfx_gl_overlay_state
    G2D_PREMUL,     // premultiplied: (ONE, ONE_MINUS_SRC_ALPHA) both
    G2D_ADD,        // text.c's CSS_LOOK_BLEND_ADD
    G2D_MULTIPLY,   // ... _MULTIPLY (DST_COLOR, ONE_MINUS_SRC_ALPHA)
    G2D_SCREEN,     // ... _SCREEN (ONE, ONE_MINUS_SRC_COLOR)
    G2D_ADD_ONE,    // (ONE, ONE) in colour and alpha: premultiplied light added to the target (the UI backgrounds, app/flag.c)
    G2D_ERASE,      // (ZERO, ONE_MINUS_SRC_ALPHA) in colour and alpha: the target made transparent where the source covers (the reveal's holes)
    G2D_COUNT,
} Gpu2DBlend;

// Compile `src` (the one GLSL body the GL backend uses too) with SM_GL_CLIP defined (clip z remapped, gfx_shader.c).
bool gpu2d_compile(GfxDevice *dev, const char *src, const char *what, GfxProgram **out);
// The same with extra defines after SM_GL_CLIP (phase 2b: "#define SM_RT_FLIP 1\n" for a pass into a target that is later sampled, gfx_shader.c).
bool gpu2d_compile_defs(GfxDevice *dev, const char *src, const char *defines, const char *what, GfxProgram **out);
// The blend state of a 2D draw (no depth test, no cull) for a pass of the given formats.
GfxState gpu2d_state(SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth, GfxPrim prim, Gpu2DBlend blend);
// Build (synchronously) the pipelines of the given blends (bit mask of 1 << Gpu2DBlend) for the screen's format, with and without depth.
void gpu2d_warm(GfxDevice *dev, const GfxProgram *p, const GfxVertexLayout *lay, GfxPrim prim, u32 blend_mask);
// The pipeline for the open pass (its colour and depth formats); NULL on a miss or with no pass open.
SDL_GPUGraphicsPipeline *gpu2d_pipeline(GfxDevice *dev, const GfxProgram *p, const GfxVertexLayout *lay, GfxPrim prim, Gpu2DBlend blend);

// std140 block images for both stages (up to 1024 bytes each), filled by member name; members the compiler dropped are ignored.
typedef struct Gpu2DBlocks { u8 b[GFX_STAGE_COUNT][1024]; } Gpu2DBlocks;
void gpu2d_blocks_init(Gpu2DBlocks *u);
void gpu2d_set(Gpu2DBlocks *u, const GfxProgram *p, GfxStage s, const char *name, const void *data, u32 n);
void gpu2d_push(SDL_GPUCommandBuffer *cb, const GfxProgram *p, const Gpu2DBlocks *u);
#endif
