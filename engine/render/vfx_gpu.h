// vfx_gpu.h — the visual effects' pass on the SDL_GPU backend (vfx_gl.h is the GL one; docs/sdl_gpu_port.md phase 3). Same draw list
// (engine/fx/vfx_draw.h), same GLSL body (vfx_glsl.h), the same semantics: blend alpha / add / subtract, the GX alpha test, per-op depth
// test and write, a second-texture mask, the frame-buffer refraction. Compiled only with SM_GPU; every call needs the gpu backend.
//
// Where it draws: into the OPEN render pass (gfx_pass_begin: the screen or a target), the way ddraw_gpu.c does. Requirements on the caller:
//   * a pass is open. If it has a depth attachment (the match's screen pass once meshes draw into it) it must have been opened with
//     `keep_depth`: the draw streams its vertices through the vertex ring, which ends and resumes the pass (docs/sdl_gpu_port.md);
//   * the pass may have no depth: ZTEST ops then draw without testing (the pipeline variant without a depth attachment);
//   * FB ops (refraction) need to COPY the pass's target: a headless screen or any target can be, a live BGRA swapchain image can't
//     (those ops are skipped, logged once): draw the match into an RGBA8 canvas instead (the CSS canvas, css/cssgpu.h).
//   * depth values are compared as the mesh renderer writes them: both compile their bodies with SM_GL_CLIP (z remapped to 0..1).
// The target is used as a "natural" one (row 0 = top, no SM_RT_FLIP), as the screen and the CSS canvas are; a target read back with
// gfx_target_read comes back top first.
#pragma once
#ifdef SM_GPU
#include "mesh.h"
#include "vfx_draw.h"

bool vfx_gpu_init(void);
void vfx_gpu_shutdown(void);

// The texture side the effect adapters create through (tex_create / tex_destroy). The model functions are NULL unless the mesh renderer
// has installed its hooks (vfx_gpu_set_models) BEFORE this is called: the adapters then skip their model effects.
VfxGpu vfx_gpu_gpu(void);

// The mesh renderer's half of model ops (VFX_OP_MODEL): created through VfxGpu, drawn in list order with the MeshView vfx_gl_draw would
// build (view_proj with the model z-bias, tint). Pass NULL to remove.
typedef struct VfxGpuModels {
    void *(*create)(void *user, const RmModel *rm);
    void (*destroy)(void *user, void *model);
    void (*warm)(void *user, const RmModel *rm);
    void (*part_material)(void *user, void *model, u32 part, const RmDraw *tmpl);
    void (*draw)(void *user, void *model, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal, const MeshView *mv);
    void *user;
} VfxGpuModels;
void vfx_gpu_set_models(const VfxGpuModels *m);

// Draw the list into the open pass. Model effects are lit as vfx_gl_draw's (`fighter_lights` by GameId, NULL: neutral).
void vfx_gpu_draw(const VfxDrawList *dl, const VfxView *v, const MeshView *const *fighter_lights);

// Pipelines built at init (programs x blends x depth modes x colour formats), and what was skipped since (tests, the stutter log).
u32 vfx_gpu_variant_count(void);
typedef struct VfxGpuStats {
    u32 fb_copies;        // frame-buffer copies made (at most one per vfx_gpu_draw)
    u32 skip_pipeline;    // ops skipped: pipeline not built (a miss)
    u32 skip_texture;     // ops skipped: a texture not uploaded yet / unknown
    u32 skip_fb;          // FB ops skipped: the target can't be copied
    u32 skip_model;       // model ops skipped: no mesh hook
    u32 skip_stream;      // lists skipped: vertex ring or upload budget spent
    u32 lin_converts;     // scene conversions around linear-light runs (two a frame with such ops: vfx_draw.h VfxState.lin)
    u32 depth_copies;     // depth copies for soft particles (at most one per vfx_gpu_draw: vfx_draw.h VfxState.soft)
} VfxGpuStats;
VfxGpuStats vfx_gpu_stats(void);
#endif
