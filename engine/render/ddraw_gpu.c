// ddraw_gpu.c — debug draw, SDL_GPU half (ddraw_gl.c is the GL one): the same GLSL body, GL_LINES as a line list (the filled shapes a triangle list), the batch
// streamed through gfx_gpu_stream_write. Needs an open render pass.
#ifdef SM_GPU
#include "ddraw.h"
#include "drawlog.h"
#include "gfx_gpu2d.h"

static struct {
    GfxProgram *prog;
    GfxVertexLayout lay;
    bool warned_nopass;
} s_g;

bool ddraw_gpu_init(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu2d_compile(dev, ddraw_glsl, "ddraw", &s_g.prog)) return false;
    GfxVertexLayout *l = &s_g.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(DDrawVert);
    l->nattrs = 2;
    l->attr[0].location = 0, l->attr[0].buffer = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].buffer = 0, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    gpu2d_warm(dev, s_g.prog, l, GFX_PRIM_LINES, 1u << G2D_ALPHA);
    gpu2d_warm(dev, s_g.prog, l, GFX_PRIM_TRIANGLES, 1u << G2D_ALPHA);   // (the filled shapes)
    return true;
}

void ddraw_gpu_shutdown(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (dev && s_g.prog) gfx_program_destroy(gfx_gpu_device(dev), s_g.prog);
    s_g.prog = NULL;
}

void ddraw_gpu_draw(const DDrawVert *v, s32 count, const f32 vp[16], bool tris)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !s_g.prog || count <= 0) return;
    if (!gfx_gpu_pass(dev)) {
        if (!s_g.warned_nopass) SDL_Log("ddraw: no render pass is open; the shapes are not drawn");
        s_g.warned_nopass = true;
        return;
    }
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, v, (u32)count * (u32)sizeof(DDrawVert), &vb)) return;
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, s_g.prog, &s_g.lay, tris ? GFX_PRIM_TRIANGLES : GFX_PRIM_LINES, G2D_ALPHA) : NULL;
    if (!pl) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    gpu2d_set(&u, s_g.prog, GFX_STAGE_VERTEX, "u_vp", vp, 64);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    gpu2d_push(gfx_gpu_cmdbuf(dev), s_g.prog, &u);
    SDL_DrawGPUPrimitives(rp, (Uint32)count, 1, 0, 0);
    drawlog_draw("ddraw", (u32)count, NULL, NULL, NULL);
}
#endif
