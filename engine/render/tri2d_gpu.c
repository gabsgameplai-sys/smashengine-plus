// tri2d_gpu.c — tri2d.h, the SDL_GPU half: the same GLSL body (GL clip space), the vertices streamed through
// gfx_gpu_stream_write, the texture the MeshImage's own, the device's shared linear clamped sampler.
#ifdef SM_GPU
#include "drawlog.h"
#include "gfx_gpu2d.h"
#include "mesh.h"
#include "tri2d.h"

#include <stddef.h>

static struct {
    GfxProgram *prog;
    GfxVertexLayout lay;
    bool failed, warned_nopass;
} s_g;

static bool gpu_init(GfxDevice *dev)
{
    if (s_g.prog) return true;
    if (s_g.failed) return false;
    if (!gpu2d_compile(dev, tri2d_glsl, "tri2d", &s_g.prog)) { s_g.failed = true; return false; }
    GfxVertexLayout *l = &s_g.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(Tri2dVert);
    l->nattrs = 4;
    l->attr[0].location = 0, l->attr[0].buffer = 0, l->attr[0].offset = offsetof(Tri2dVert, x), l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].buffer = 0, l->attr[1].offset = offsetof(Tri2dVert, u), l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[2].location = 2, l->attr[2].buffer = 0, l->attr[2].offset = offsetof(Tri2dVert, mul), l->attr[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    l->attr[3].location = 3, l->attr[3].buffer = 0, l->attr[3].offset = offsetof(Tri2dVert, add), l->attr[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    gpu2d_warm(dev, s_g.prog, l, GFX_PRIM_TRIANGLES, 1u << G2D_ALPHA | 1u << G2D_ADD);
    return true;
}

void tri2d_gpu_draw(const MeshImage *tex, const Tri2dVert *v, u32 n, Tri2dBlend blend)
{
    GfxDevice *dev = gfx_gpu_current();
    SDL_GPUTexture *t = (SDL_GPUTexture *)mesh_image_native(tex);
    if (!dev || !t || !gpu_init(dev)) return;
    if (!gfx_gpu_pass(dev)) {
        if (!s_g.warned_nopass) SDL_Log("tri2d: no render pass is open; the triangles are not drawn");
        s_g.warned_nopass = true;
        return;
    }
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, v, n * (u32)sizeof *v, &vb)) return;
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);   // (after the write: it may have split the pass)
    const Gpu2DBlend b = blend == TRI2D_ADD ? G2D_ADD : G2D_ALPHA;
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, s_g.prog, &s_g.lay, GFX_PRIM_TRIANGLES, b) : NULL;
    if (!pl) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    int slot = gfx_program_sampler(s_g.prog, GFX_STAGE_FRAGMENT, "u_tex");
    if (slot >= 0) {
        SDL_GPUTextureSamplerBinding sb = { t, gfx_gpu_sampler(dev, true, false, false) };
        SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &sb, 1);
    }
    gpu2d_push(gfx_gpu_cmdbuf(dev), s_g.prog, &u);
    SDL_DrawGPUPrimitives(rp, n, 1, 0, 0);
    drawlog_draw("tri2d", n, NULL, NULL, NULL);
}

void tri2d_gpu_warm(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu_init(dev) || !gfx_gpu_pass(dev)) return;
    (void)gpu2d_pipeline(dev, s_g.prog, &s_g.lay, GFX_PRIM_TRIANGLES, G2D_ALPHA);   // (a miss queues its build)
    (void)gpu2d_pipeline(dev, s_g.prog, &s_g.lay, GFX_PRIM_TRIANGLES, G2D_ADD);
}

void tri2d_gpu_shutdown(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (dev && s_g.prog) gfx_program_destroy(gfx_gpu_device(dev), s_g.prog);
    s_g.prog = NULL;
    s_g.failed = false;
}
#endif
