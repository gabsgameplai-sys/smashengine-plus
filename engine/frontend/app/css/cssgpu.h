// cssgpu.h — what the character select's gpu halves share (bg_gpu.c, draw_gpu.c, bakedart_gpu.c, cssview.c): the CANVAS, the fullscreen
// pass helper and the pipeline set (docs/sdl_gpu_port.md "Phase 2b"). Compiled only with SM_GPU; every function needs the gpu backend.
//
// The canvas. On the gl backend the select screen draws into whatever framebuffer is bound (the screen's). On the gpu backend it draws
// into an RGBA8 target of the screen's size instead (never the swapchain image: that can't be sampled or copied), and cg_frame_end draws
// the canvas to the screen. The rim light's backdrop, the text blend modes that read what is under the text and the background's grade
// all need a texture of the picture so far, and the canvas is that texture.
//
// Orientation (gfx_shader.c, SM_RT_FLIP): a pass into a target that is later SAMPLED draws with clip y negated, so its memory holds
// what GL's does (v = 0 at row 0 = the image's bottom for a screen-sized pass, the image's top for art) and shaders are the GL ones.
// The canvas and the screen are natural (row 0 = top); the passes that sample "the picture so far" (backdrop, the final blit) flip v.
#pragma once
#ifdef SM_GPU
#include "gfx_gpu2d.h"
#include "gfx_gpu.h"

typedef struct CgProg {
    GfxProgram *p;
    GfxVertexLayout lay;
    bool has_lay;
} CgProg;

// Pipeline flavours of the select screen's passes.
typedef enum CgMode {
    CG_OPAQUE,        // no blend, no depth
    CG_PREMUL,        // (ONE, ONE_MINUS_SRC_ALPHA), colour and alpha
    CG_ONE_ONE,       // (ONE, ONE), colour and alpha: the bloom's up chain
    CG_DEPTH,         // opaque, depth test LESS and write (the scene's shards, needles and core)
    CG_DEPTH_PREMUL,  // premultiplied, depth test LESS, no depth write (the scene's ribbons)
    CG_DEPTH_ALWAYS,  // opaque, depth test ALWAYS and write (a fullscreen pass that sets the depth from its shader: the bloom composite)
    CG_COUNT,
} CgMode;

// The canvas blit of cg_frame_end over what the screen holds (premultiplied alpha: a canvas with holes) instead of replacing it.
void cg_blit_alpha(bool on);
// The canvas as it is onto the screen now, opaque; the screen's pass stays open (see cssview_stencil).
void cg_blit_now(void);

GfxDevice *cg_dev(void);
// Compile a body (the one GLSL of both backends) with the GL-clip prelude, and `rt_flip` for a pass into a sampled target.
bool cg_compile(CgProg *out, const char *src, bool rt_flip, const char *extra_defines, const char *what);
void cg_destroy(CgProg *p);
// A pipeline for (program, mode) in a pass of the given formats. sync: build here (init only); else a lookup (NULL on a miss, logged).
SDL_GPUGraphicsPipeline *cg_pipeline(const CgProg *p, CgMode mode, SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth, bool sync);
// Build now, at init, the pipelines of `mode` for the target formats a pass may have.
void cg_warm(const CgProg *p, CgMode mode, SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth);
// The format of a GfxFormat target.
SDL_GPUTextureFormat cg_fmt(GfxFormat f);

// std140 members by name in whichever stage declares them.
void cg_set(Gpu2DBlocks *u, const CgProg *p, const char *name, const void *data, u32 n);
// One texture of a draw: the sampler it is bound to in the shader by name.
typedef struct CgTex {
    const char *name;
    SDL_GPUTexture *tex;
    bool linear;
    bool mips;     // sample the whole mip chain (a baked portrait's)
} CgTex;
// Bind pipeline, the textures and uniforms to the open pass, and draw `count` vertices (3: the fullscreen triangle). `vb` (or NULL): vertex buffer 0.
bool cg_draw(const CgProg *p, SDL_GPUGraphicsPipeline *pl, const Gpu2DBlocks *u, const CgTex *t, int nt, const SDL_GPUBufferBinding *vb, u32 count);

// ---- the canvas and the frame ----
// Begin the select screen's drawing for a frame: end the screen's pass (the app opened it), make the canvas w x h. No pass is open after.
// The next cg_frame_begin makes the canvas floating point (RGBA16F) instead of RGBA8: the match scene's HDR (postfx.h). Off again for the select screens.
void cg_canvas_hdr(bool on);
bool cg_canvas_is_hdr(void);   // in a frame whose canvas is floating point
bool cg_frame_begin(u32 w, u32 h);
// Open a pass over the canvas if none is (load: keep what is there; clear: the colour), and make it the one the 2D renderers draw into.
bool cg_canvas_pass(bool clear, f32 r, f32 g, f32 b);
// The same with the clear's alpha (0: a transparent canvas, cssview_tv_layer's). A pass already open over the canvas is kept, uncleared.
bool cg_canvas_pass_rgba(bool clear, f32 r, f32 g, f32 b, f32 a);
// End the open pass, whatever it is (no-op with none).
void cg_pass_end(void);
// End the canvas pass, open the screen's pass again (loading) and draw the canvas into it. The screen pass stays open, as main.c expects.
void cg_frame_end(bool blit);
// The screen's pass reopened WITH depth (cleared): after a cg_frame_end whose later draws include meshes.
void cg_screen_pass_depth(void);   // blit false: the frame drew nothing (the screen pass reopens as it was)
GfxTarget *cg_canvas(void);
u32 cg_canvas_w(void);
u32 cg_canvas_h(void);
// Is a canvas frame in progress (between cg_frame_begin and cg_frame_end)?
bool cg_in_frame(void);

// Init: the copy programs and the canvas blit's pipelines. Call once after the 2D renderers' (which warm the canvas format too).
bool cg_init(void);
void cg_shutdown(void);

// The picture so far (the canvas) halved three times into three RGBA8 targets (RT orientation, sizes W >> 1, >> 2, >> 3): the rim
// light's backdrop. The canvas pass is ended and, if it was open, opened again loading. cg_backdrop() is the smallest (NULL before the
// first capture).
void cg_capture_backdrop(void);
SDL_GPUTexture *cg_backdrop(void);
// The canvas as it is, whole, copied into a texture of its own (the names' cut-out bands show it): NULL when it can't be had. The canvas pass is
// opened again as it was.
// slot 0: the names' cut-out; slot 1: the cell windows' source (the second backdrop, dr_capture_window); slot 2: cssview_tv_layer's picture;
// slot 3: the blend batch's picture so far (draw_gpu.c dg_blend).
SDL_GPUTexture *cg_capture_bg_full(s32 slot);
#endif
