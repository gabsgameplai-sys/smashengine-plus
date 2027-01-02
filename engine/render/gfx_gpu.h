// gfx_gpu.h — the SDL_GPU backend's own surface (gfx_gpu.c). Only files of the gpu backend include it (the
// *_gpu.c renderer halves, the shader and pipeline modules, Dear ImGui's SDL_GPU glue); the GL backend's files keep
// including gfx_gl.h. Compiled only with SM_GPU; every function needs `gfx_backend_name()` to be "gpu".
//
// Lifetimes and threads: the device, its command buffer, the open pass and the upload ring belong to the render
// (main) thread. The accessors below return handles valid until the next gfx_frame_submit (the command buffer and
// pass) or gfx_device_destroy (the device). Shader and pipeline CREATION is allowed on other threads (gfx_shader.h).
//
// The frame, as the backend runs it:
//   gfx_frame_begin   advance the upload ring (waiting for the slot's fence if the GPU still reads it), take a command
//                     buffer, flush what was queued, wait for the next swapchain image (live) or use the offscreen target
//   gfx_gpu_upload_*  copy into the ring's staging buffer now, record the GPU copy later
//   gfx_pass_begin    record the queued uploads (a copy pass), then open the render pass
//   gfx_gpu_pass()    the open SDL_GPURenderPass: bind pipelines, samplers, buffers, push uniforms, draw
//   gfx_pass_end
//   gfx_frame_submit  clear-only pass if nothing drew to the screen, submit with a fence, present (live)
// A pass may be open only between gfx_pass_begin and gfx_pass_end; uploads and target reads are legal only outside one.
#pragma once
#include <SDL3/SDL_gpu.h>

#include "gfx.h"

SDL_GPUDevice *gfx_gpu_device(GfxDevice *dev);
// The frame's command buffer, acquired on demand (also outside a frame: an offline bake). NULL if the device is gone.
SDL_GPUCommandBuffer *gfx_gpu_cmdbuf(GfxDevice *dev);
// The open render pass, NULL when none.
SDL_GPURenderPass *gfx_gpu_pass(GfxDevice *dev);
// The screen's colour format: the swapchain's (live) or RGBA8 (headless). What a pipeline drawing to the screen needs.
SDL_GPUTextureFormat gfx_gpu_screen_format(GfxDevice *dev);
// The screen's depth format (D32F: Metal has no D24) and a target's formats.
SDL_GPUTextureFormat gfx_gpu_depth_format(void);
SDL_GPUTextureFormat gfx_gpu_target_format(const GfxTarget *t);
// A target's colour texture (sampleable once its pass has ended) and depth texture (NULL: none).
SDL_GPUTexture *gfx_gpu_target_texture(const GfxTarget *t);
SDL_GPUTexture *gfx_gpu_target_depth(const GfxTarget *t);

// ---- uploads -----------------------------------------------------------------------------------------
// Staging transfer buffers in a ring of GFX_GPU_UPLOAD_SLOTS, one per frame in flight, each created once on first use
// ($SM_GFX_UPLOAD_MB megabytes, default 16): nothing is allocated per frame, and a slot is rewritten only after the
// fence of the frame that last read it has signalled. Data is copied into the slot at once (the caller's memory is
// free on return); the GPU copy is recorded before the next pass or at submit.
//
// Both return false and copy nothing when the frame's budget is spent (or the command list is full, or the piece alone
// is larger than a slot): the caller keeps its data and retries next frame, as models_pump's budget does. A piece larger
// than the slot is logged and never fits: split it by rows (or raise $SM_GFX_UPLOAD_MB).
//
// `data` is tightly packed rows of region->w pixels (compressed formats: block rows). The region's texture must have
// SDL_GPU_TEXTUREUSAGE_SAMPLER (or whatever the caller binds) set; mip, layer and z come from the region.
#define GFX_GPU_UPLOAD_SLOTS 3
bool gfx_gpu_upload_texture(GfxDevice *dev, const SDL_GPUTextureRegion *region, const void *data, size_t size);
bool gfx_gpu_upload_buffer(GfxDevice *dev, SDL_GPUBuffer *buf, u32 dst_offset, const void *data, u32 size);
// Bytes still free in this frame's slot (for a pump that wants to stop before it overshoots).
u32 gfx_gpu_upload_remaining(GfxDevice *dev);
// Record the queued copies now (a copy pass in the current command buffer). Called by the backend before a pass and at
// submit; a renderer that wants its data visible to a read in the same frame can call it. Not inside a pass.
void gfx_gpu_upload_flush(GfxDevice *dev);
// Drop this frame's queued copies into `tex` (call before releasing a texture that may have an upload queued: a copy
// recorded at the next flush would read a released texture).
void gfx_gpu_upload_forget(GfxDevice *dev, const SDL_GPUTexture *tex);

// ---- phase 2a: what the 2D renderers (ui_render_gpu.c, ddraw_gpu.c, imgarray_gpu.c, text_gpu.c) share ----------------
// The device (the renderers' init has no device argument: there is one).
GfxDevice *gfx_gpu_current(void);
// The device's pipeline registry (gfx_pipeline.h), created on first use, destroyed with the device.
struct GfxPipelineCache *gfx_gpu_pipelines(GfxDevice *dev);
// The open pass's colour format and depth format (INVALID: no depth attached): what a pipeline drawn in it must declare.
bool gfx_gpu_pass_formats(GfxDevice *dev, SDL_GPUTextureFormat *color, SDL_GPUTextureFormat *depth);
// Samplers by (filter, mip chain, wrap): a small cache owned by the device (never release these).
SDL_GPUSampler *gfx_gpu_sampler(GfxDevice *dev, bool linear, bool mips, bool repeat);

// Streaming vertex data, for geometry built every frame: a per-frame-slot ring of GPU vertex buffers (GFX_GPU_UPLOAD_SLOTS of
// them, chunks of `$SM_GFX_STREAM_MB` each, default 8, created once on first use, bump-allocated and reset when the slot comes round
// again after its fence, like the upload ring: nothing is allocated per frame once the chunks a frame needs exist; a frame that
// outgrows its chunks gets another, up to 8, made then and kept). The data goes into the ring's own staging buffer
// (not the upload ring's: it has its own budget) and is copied by a command buffer of its own submitted just before the
// one that draws with it, so a write does not end the open pass. It does when other uploads are queued (a glyph atlas band:
// gfx_gpu_pass_sync, below): the pass ENDS, the copies are recorded and THE SAME PASS BEGINS AGAIN with every load op =
// load. Consequences for the caller, as that may happen:
//   * re-fetch gfx_gpu_pass() after the write (the handle may have changed) and re-bind everything;
//   * pass state set on the render pass (viewport, scissor) may be lost: set it after the write;
//   * a pass that uses depth must have been opened with keep_depth, or the depth is discarded by a split.
// False (nothing queued, logged once a frame) when the ring is spent (every chunk full, or one write bigger than a chunk): skip the draw.
bool gfx_gpu_stream_write(GfxDevice *dev, const void *data, u32 size, SDL_GPUBufferBinding *out);
// The same split for any upload queued while a pass is open (a glyph atlas band, a texture): the copies are recorded
// now and the pass resumes. No-op with nothing queued or no pass open. The pass handle changes.
bool gfx_gpu_pass_sync(GfxDevice *dev);

// ---- phase 2b: what the character select's drawing needs (css/bg_gpu.c, draw.c, bakedart.c, text_gpu.c) ---------------------
// A readback that never stalls: start it after the pass that drew the texture has ENDED (outside a pass; the copy is recorded
// in the open command buffer), poll it on later frames; it is done when the frame's submit has finished on the GPU (a
// fence). One at a time per object (start returns false while busy). `bpp` is the texture's bytes a pixel; rows top first.
typedef struct GfxReadback GfxReadback;
GfxReadback *gfx_gpu_readback_create(GfxDevice *dev, u32 size);
void gfx_gpu_readback_destroy(GfxDevice *dev, GfxReadback *r);
bool gfx_gpu_readback_start(GfxDevice *dev, GfxReadback *r, SDL_GPUTexture *tex, u32 w, u32 h, u32 bpp);
bool gfx_gpu_readback_poll(GfxDevice *dev, GfxReadback *r, void *dst, u32 size);   // true once, when the data has arrived
bool gfx_gpu_readback_busy(const GfxReadback *r);
// Mip chain of a texture made with SAMPLER | COLOR_TARGET and num_levels > 1 (after its level 0 was rendered or its upload
// queued). Outside a pass.
bool gfx_gpu_generate_mips(GfxDevice *dev, SDL_GPUTexture *tex);
// Run `fn` between two halves of the open pass: the pass ends, queued uploads are recorded, fn records outside-a-pass commands on
// the command buffer (copies, mips, readbacks), the same pass resumes with every load op = load and keep_depth. Pass state is lost
// (as gfx_gpu_stream_write). With no pass open fn just runs.
typedef void (*GfxPassFn)(SDL_GPUCommandBuffer *cb, void *arg);
bool gfx_gpu_pass_interrupt(GfxDevice *dev, GfxPassFn fn, void *arg);
// A texture-to-texture copy of the top-left w x h (same format), in or outside a pass (splits the pass when one is open).
bool gfx_gpu_copy_texture(GfxDevice *dev, SDL_GPUTexture *src, SDL_GPUTexture *dst, u32 w, u32 h);
// The target of the open pass (the screen's own GfxTarget for the screen). False with no pass open.
bool gfx_gpu_pass_active_target(GfxDevice *dev, GfxTarget **t);
GfxTarget *gfx_gpu_pass_offscreen(GfxDevice *dev);   // the open pass's offscreen target (a studio's mesh target), else NULL
// Can the screen's texture be copied or sampled? True headless (an offscreen target), false on a live swapchain image.
bool gfx_gpu_screen_readable(GfxDevice *dev);
// A texture upload that bypasses the ring and its budget: its own transfer buffer, copied at once in the command buffer (outside a
// pass), freed by SDL when the GPU is done. For the rare big piece (a screenshot run's first flames, a render of a whole bake): the
// frame loop's uploads go through gfx_gpu_upload_texture and its budget.
bool gfx_gpu_upload_texture_now(GfxDevice *dev, const SDL_GPUTextureRegion *region, const void *data, size_t size);
// A colour target with a mip chain (rendered at level 0, then gfx_gpu_generate_mips): baked portraits, whose pictures are sampled minified.
GfxTarget *gfx_gpu_target_create_levels(GfxDevice *dev, u32 w, u32 h, GfxFormat fmt, u32 levels);

// ---- phase 4: what the mesh renderer needs (mesh_gpu.c) ----------------------------------------------------------------------
// Counts the passes begun; state set on a render pass (viewport, scissor) is lost with it, so a renderer that keeps such state re-applies it
// when this changes.
u32 gfx_gpu_pass_serial(GfxDevice *dev);
// Draw a nested piece into another target from inside a frame (the Melee reflection, a bake): the open pass ends and `pd` begins; pop ends
// that one and resumes the first with every load op = load. The first pass must have been opened with keep_depth if it has depth. Two levels.
bool gfx_gpu_pass_push(GfxDevice *dev, const GfxPassDesc *pd);
bool gfx_gpu_pass_pop(GfxDevice *dev);
// Uploads on a command buffer of their own, submitted at once: legal inside a render pass and outside a frame, with no frame budget; the data
// is on the GPU before the frame's own command buffer runs (it is committed later). One transfer buffer per call.
bool gfx_gpu_side_upload_texture(GfxDevice *dev, const SDL_GPUTextureRegion *region, const void *data, size_t size);
bool gfx_gpu_side_upload_buffer(GfxDevice *dev, SDL_GPUBuffer *buf, u32 dst_offset, const void *data, u32 size);
// A small texture write for this frame's draws (up to 256 KB: the mesh pass's per-draw tables), legal inside a render pass: staged in the
// upload slot's buffer and copied, with the frame's other such writes, by one command buffer submitted just before the frame's own. The
// texture must not be written again in the same frame by any other path, nor released before the frame is submitted. Falls back to
// gfx_gpu_side_upload_texture ($SM_GFX_DEFER_UPLOADS=0 always does).
bool gfx_gpu_defer_upload_texture(GfxDevice *dev, const SDL_GPUTextureRegion *region, const void *data, size_t size);

// ---- the screen's frame into a texture (the match-end freeze, app/victoryfx.c) ---------------------------------------------
// Between begin and end every pass on the screen (gfx_pass_begin with no target, the canvas's blit back, a bloom's composite) draws
// into a device-owned texture of the screen's size and format with its own depth, instead of the swapchain image (which can't be
// sampled); its first pass clears it as a frame's first pass clears the screen. Both need no pass open (end closes one). After the
// end the screen is as it was before the begin; the capture stays sampleable (natural orientation: row 0 is the top) until the next
// begin or a size change. NULL: nothing captured yet. No readback: the picture never leaves the GPU.
bool gfx_gpu_screen_capture_begin(GfxDevice *dev);
bool gfx_gpu_screen_capture_end(GfxDevice *dev);
SDL_GPUTexture *gfx_gpu_screen_capture(GfxDevice *dev, u32 *w, u32 *h);

// ---- the SDL_GPU driver (docs/sdl_gpu_port.md "Windows and Linux") ---------------------------------------------------------------
// The driver gpu_device_create asks SDL for: $SM_GPU_DRIVER (vulkan, direct3d12, metal) when set, which is then forced (no other is
// tried), else the platform's default (NULL: SDL's own order). An unforced choice that fails falls back to the other drivers SDL has.
const char *gfx_gpu_driver_choice(void);
bool gfx_gpu_driver_forced(void);

// ---- a lost device (docs/sdl_gpu_port.md "A lost device") -------------------------------------------------------------------
// A GPU hang or reset (D3D12's DXGI_ERROR_DEVICE_HUNG / REMOVED / RESET, Vulkan's VK_ERROR_DEVICE_LOST) is detected from the error of
// a failed SDL call: gfx_gpu_note_failure(where) reads SDL_GetError() and returns true if it names one. The first one is logged and
// latches the device lost; from then on nothing is sent to the device (no frame begins, no command buffer, no pipeline or shader is
// made, no submit), so a hung driver isn't fed more work. Any thread.
bool gfx_gpu_note_failure(const char *where);
bool gfx_gpu_is_lost(void);
// The device as "SDL_GPU <driver> | <device> | <driver version>" (the string the perf probe and the lost-device record use).
const char *gfx_gpu_renderer_string(GfxDevice *dev);
// Windows, $SM_GPU_DEBUG on D3D12: the debug layer's stored messages logged, with where they were found (no-op elsewhere).
void gfx_gpu_debug_poll(const char *where);
