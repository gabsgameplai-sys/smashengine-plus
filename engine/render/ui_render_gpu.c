// ui_render_gpu.c — draw-list rasterizer, SDL_GPU half (ui_render_gl.c is the GL one; docs/sdl_gpu_port.md phase 2a).
// The same GLSL body as GL (ui_render_glsl, compiled with the GL-clip prelude), one pipeline per target format (alpha blend,
// no depth), the triangle batch streamed through gfx_gpu_stream_write. Needs an open render pass (the app opens the screen's
// before the frame's drawing).
#ifdef SM_GPU
#include "gfx_gpu2d.h"
#include "drawlog.h"
#include "ui_render.h"

static struct {
    GfxProgram *prog;
    GfxVertexLayout lay;
    bool warned_nopass;
} s_g;

bool ui_render_gpu_init(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu2d_compile(dev, ui_render_glsl, "ui_render", &s_g.prog)) return false;
    GfxVertexLayout *l = &s_g.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(UiVert);
    l->nattrs = 2;
    l->attr[0].location = 0, l->attr[0].buffer = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].buffer = 0, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    gpu2d_warm(dev, s_g.prog, l, GFX_PRIM_TRIANGLES, 1u << G2D_ALPHA | 1u << G2D_ERASE);
    return true;
}

void ui_render_gpu_shutdown(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (dev && s_g.prog) gfx_program_destroy(gfx_gpu_device(dev), s_g.prog);
    s_g.prog = NULL;
}

static bool s_erase;
void ui_render_gpu_set_erase(bool on) { s_erase = on; }

void ui_render_gpu_draw(const UiVert *v, s32 count, const f32 xform[4])
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !s_g.prog || count <= 0) return;
    if (!gfx_gpu_pass(dev)) {
        if (!s_g.warned_nopass) SDL_Log("ui_render: no render pass is open; the draw list is not drawn");
        s_g.warned_nopass = true;
        return;
    }
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, v, (u32)count * (u32)sizeof(UiVert), &vb)) return;   // (may have split the pass: fetch it after)
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, s_g.prog, &s_g.lay, GFX_PRIM_TRIANGLES, s_erase ? G2D_ERASE : G2D_ALPHA) : NULL;
    if (!pl) return;   // (a miss: logged by the registry, the draw is skipped this frame)
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    gpu2d_set(&u, s_g.prog, GFX_STAGE_VERTEX, "u_xform", xform, 16);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    gpu2d_push(gfx_gpu_cmdbuf(dev), s_g.prog, &u);
    SDL_DrawGPUPrimitives(rp, (Uint32)count, 1, 0, 0);
    drawlog_draw("ui", (u32)count, NULL, NULL, NULL);
}
#endif
