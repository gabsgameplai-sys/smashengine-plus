// gfx_gpu2d.c — see gfx_gpu2d.h.
#ifdef SM_GPU
#include "gfx_gpu2d.h"

#include <stdio.h>
#include <string.h>

bool gpu2d_compile(GfxDevice *dev, const char *src, const char *what, GfxProgram **out)
{
    GfxShaderDesc d = { src, "#define SM_GL_CLIP 1\n", what, GFX_OPT_DEFAULT };
    return gfx_shader_compile(gfx_gpu_device(dev), &d, out);
}

bool gpu2d_compile_defs(GfxDevice *dev, const char *src, const char *defines, const char *what, GfxProgram **out)
{
    char def[256];
    snprintf(def, sizeof def, "#define SM_GL_CLIP 1\n%s", defines ? defines : "");
    GfxShaderDesc d = { src, def, what, GFX_OPT_DEFAULT };
    return gfx_shader_compile(gfx_gpu_device(dev), &d, out);
}

GfxState gpu2d_state(SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth, GfxPrim prim, Gpu2DBlend b)
{
    GfxState s = gfx_state_default(color);
    s.prim = prim;
    s.depth_format = depth;   // (a pass with depth attached wants pipelines that declare it; the test and the write stay off)
    s.blend = true;
    s.color_op = s.alpha_op = GFX_BO_ADD;
    s.src_alpha = GFX_BF_ONE, s.dst_alpha = GFX_BF_ONE_MINUS_SRC_ALPHA;
    switch (b) {
    case G2D_PREMUL: s.src_color = GFX_BF_ONE, s.dst_color = GFX_BF_ONE_MINUS_SRC_ALPHA; break;
    case G2D_ADD: s.src_color = GFX_BF_SRC_ALPHA, s.dst_color = GFX_BF_ONE; break;
    case G2D_MULTIPLY: s.src_color = GFX_BF_DST_COLOR, s.dst_color = GFX_BF_ONE_MINUS_SRC_ALPHA; break;
    case G2D_SCREEN: s.src_color = GFX_BF_ONE, s.dst_color = GFX_BF_ONE_MINUS_SRC_COLOR; break;
    case G2D_ERASE: s.src_color = s.src_alpha = GFX_BF_ZERO, s.dst_color = s.dst_alpha = GFX_BF_ONE_MINUS_SRC_ALPHA; break;
    case G2D_ADD_ONE: s.src_color = s.src_alpha = GFX_BF_ONE, s.dst_color = s.dst_alpha = GFX_BF_ONE; break;
    default: s.src_color = GFX_BF_SRC_ALPHA, s.dst_color = GFX_BF_ONE_MINUS_SRC_ALPHA; break;
    }
    return s;
}

void gpu2d_warm(GfxDevice *dev, const GfxProgram *p, const GfxVertexLayout *lay, GfxPrim prim, u32 blend_mask)
{
    GfxPipelineCache *pc = gfx_gpu_pipelines(dev);
    // the screen's format, and the CSS canvas's RGBA8 when the swapchain is not (the character select draws into the canvas)
    const SDL_GPUTextureFormat fmts[2] = { gfx_gpu_screen_format(dev), SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM };
    for (int f = 0; f < 2; f++) {
        if (f && fmts[1] == fmts[0]) break;
        for (int b = 0; b < G2D_COUNT; b++) {
            if (!(blend_mask >> b & 1u)) continue;
            for (int dep = 0; dep < 2; dep++) {
                GfxState s = gpu2d_state(fmts[f], dep ? gfx_gpu_depth_format() : SDL_GPU_TEXTUREFORMAT_INVALID, prim, (Gpu2DBlend)b);
                gfx_pipeline_get_sync(pc, p, lay, &s);
            }
        }
    }
}

SDL_GPUGraphicsPipeline *gpu2d_pipeline(GfxDevice *dev, const GfxProgram *p, const GfxVertexLayout *lay, GfxPrim prim, Gpu2DBlend blend)
{
    SDL_GPUTextureFormat cf, df;
    if (!gfx_gpu_pass_formats(dev, &cf, &df)) return NULL;
    GfxState s = gpu2d_state(cf, df, prim, blend);
    return gfx_pipeline_get(gfx_gpu_pipelines(dev), p, lay, &s);
}

void gpu2d_blocks_init(Gpu2DBlocks *u) { memset(u, 0, sizeof *u); }

void gpu2d_set(Gpu2DBlocks *u, const GfxProgram *p, GfxStage s, const char *name, const void *data, u32 n)
{
    const GfxUniformMember *m = gfx_program_uniform(p, s, name);
    if (m && m->offset + n <= sizeof u->b[s] && m->offset + n <= p->info[s].uniform_size) memcpy(u->b[s] + m->offset, data, n);
}

void gpu2d_push(SDL_GPUCommandBuffer *cb, const GfxProgram *p, const Gpu2DBlocks *u)
{
    if (p->info[GFX_STAGE_VERTEX].num_uniform_buffers) SDL_PushGPUVertexUniformData(cb, 0, u->b[GFX_STAGE_VERTEX], p->info[GFX_STAGE_VERTEX].uniform_size);
    if (p->info[GFX_STAGE_FRAGMENT].num_uniform_buffers) SDL_PushGPUFragmentUniformData(cb, 0, u->b[GFX_STAGE_FRAGMENT], p->info[GFX_STAGE_FRAGMENT].uniform_size);
}
#endif
