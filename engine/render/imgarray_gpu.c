// imgarray_gpu.c — see imgarray.h. SDL_GPU half (imgarray_gl.c is the GL one): a 2D array texture, BC3 where the device
// takes it (Metal on a Mac does; SM_NO_S3TC forces RGBA8), the same mip chain made on the CPU, the same effects shader body
// (imgarray_glsl.h), premultiplied blend, a linear + mip + clamp sampler. Textures upload through the upload ring
// (gfx_gpu_upload_texture); a layer that doesn't fit this frame's budget is dropped with a log line (the GL half has no budget).
#ifdef SM_GPU
#include <stdlib.h>
#include <string.h>

#include "bctex.h"
#include "drawlog.h"
#include "gfx_gpu2d.h"
#include "imgarray.h"
#include "imgarray_glsl.h"

#define MAX_MIPS 8

struct ImgArray {
    SDL_GPUTexture *tex;
    u32 w, h, layers, levels;
    bool bc3;
    size_t bytes;
};

static struct {
    bool tried, ok;
    GfxProgram *prog;
    GfxVertexLayout lay;
} s_ia;

static bool init(GfxDevice *dev)
{
    if (s_ia.tried) return s_ia.ok;
    s_ia.tried = true;
    if (!gpu2d_compile(dev, kImgArrayGLSL, "imgarray", &s_ia.prog)) return false;
    GfxVertexLayout *l = &s_ia.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = 16;
    l->nattrs = 2;
    l->attr[0].location = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    gpu2d_warm(dev, s_ia.prog, l, GFX_PRIM_TRIANGLES, 1u << G2D_PREMUL);
    s_ia.ok = true;
    return true;
}

static u32 level_dim(u32 d, u32 l)
{
    d >>= l;
    return d ? d : 1;
}

static bool upload_level(GfxDevice *dev, ImgArray *a, u32 level, u32 layer, const void *data, size_t size)
{
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = a->tex;
    r.mip_level = level, r.layer = layer;
    r.w = level_dim(a->w, level), r.h = level_dim(a->h, level), r.d = 1;
    return gfx_gpu_upload_texture(dev, &r, data, size);
}

ImgArray *imgarray_gpu_create(u32 w, u32 h, u32 layers)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!w || !h || !layers || !dev || !init(dev)) return NULL;
    ImgArray *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->w = w, a->h = h, a->layers = layers;
    a->bc3 = !getenv("SM_NO_S3TC") && SDL_GPUTextureSupportsFormat(gfx_gpu_device(dev), SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM,
                                                                   SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    a->levels = 1;
    while (a->levels < MAX_MIPS && level_dim(w, a->levels) >= 4 && level_dim(h, a->levels) >= 4) a->levels++;
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    ci.format = a->bc3 ? SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w, ci.height = h, ci.layer_count_or_depth = layers, ci.num_levels = a->levels;
    a->tex = SDL_CreateGPUTexture(gfx_gpu_device(dev), &ci);
    if (!a->tex) {
        SDL_Log("imgarray: texture array %ux%ux%u: %s", w, h, layers, SDL_GetError());
        free(a);
        return NULL;
    }
    // Layers start transparent (GL's zeroed storage): zeros through the ring, best effort (a layer is drawn only after its set_layer in practice).
    bool zeroed = true;
    for (u32 l = 0; l < a->levels; l++) {
        u32 lw = level_dim(w, l), lh = level_dim(h, l);
        size_t n = a->bc3 ? bc_size(BC_FMT_BC3, lw, lh) : (size_t)lw * lh * 4;
        a->bytes += n * layers;
        u8 *zero = calloc(1, n);
        for (u32 ly = 0; ly < layers && zero; ly++) zeroed &= upload_level(dev, a, l, ly, zero, n);
        free(zero);
    }
    if (!zeroed) SDL_Log("imgarray: the upload budget did not take the initial zeros of a %ux%ux%u array; unset layers are undefined until set", w, h, layers);
    return a;
}

void imgarray_gpu_destroy(ImgArray *a)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!a) return;
    if (dev && a->tex) gfx_gpu_upload_forget(dev, a->tex), SDL_ReleaseGPUTexture(gfx_gpu_device(dev), a->tex);   // (released when the GPU is done with it)
    free(a);
}

size_t imgarray_gpu_bytes(const ImgArray *a) { return a ? a->bytes : 0; }
bool imgarray_gpu_compressed(const ImgArray *a) { return a && a->bc3; }

void imgarray_gpu_set_layer(ImgArray *a, u32 layer, const u8 *rgba)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!a || !dev || layer >= a->layers || !rgba) return;
    u8 *cur = malloc((size_t)a->w * a->h * 4), *next = malloc((size_t)a->w * a->h * 4);
    u8 *blk = a->bc3 ? malloc(bc_size(BC_FMT_BC3, a->w, a->h)) : NULL;
    memcpy(cur, rgba, (size_t)a->w * a->h * 4);
    bool ok = true;
    for (u32 l = 0; l < a->levels; l++) {
        u32 lw = level_dim(a->w, l), lh = level_dim(a->h, l);
        if (a->bc3) {
            bc3_encode(cur, lw, lh, blk);
            ok &= upload_level(dev, a, l, layer, blk, bc_size(BC_FMT_BC3, lw, lh));
        } else {
            ok &= upload_level(dev, a, l, layer, cur, (size_t)lw * lh * 4);
        }
        if (l + 1 == a->levels) break;
        // the next level: a 2x2 box (premultiplied), an odd last row or column folded in (as the GL half)
        u32 nw = level_dim(a->w, l + 1), nh = level_dim(a->h, l + 1);
        for (u32 y = 0; y < nh; y++)
            for (u32 x = 0; x < nw; x++)
                for (int c = 0; c < 4; c++) {
                    u32 x0 = 2 * x, y0 = 2 * y, x1 = x0 + 1 < lw ? x0 + 1 : x0, y1 = y0 + 1 < lh ? y0 + 1 : y0;
                    u32 s = cur[((size_t)y0 * lw + x0) * 4 + c] + cur[((size_t)y0 * lw + x1) * 4 + c] + cur[((size_t)y1 * lw + x0) * 4 + c] +
                            cur[((size_t)y1 * lw + x1) * 4 + c];
                    next[((size_t)y * nw + x) * 4 + c] = (u8)((s + 2) / 4);
                }
        u8 *t = cur;
        cur = next, next = t;
    }
    free(cur);
    free(next);
    free(blk);
    if (!ok) SDL_Log("imgarray: layer %u of %ux%u not uploaded: this frame's upload budget is spent", layer, a->w, a->h);
    gfx_gpu_pass_sync(dev);   // (called inside a pass: the copy is recorded now so this frame's draws see it)
}

void imgarray_gpu_draw(const ImgArray *a, const ImgArrayDraw *d)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!a || !dev || !s_ia.ok || !gfx_gpu_pass(dev)) return;
    const f32 *cl = d->clip, *uv = d->uv;
    const f32 v[24] = {
        cl[0], cl[1], uv[0], uv[1], cl[2], cl[1], uv[2], uv[1], cl[2], cl[3], uv[2], uv[3],
        cl[0], cl[1], uv[0], uv[1], cl[2], cl[3], uv[2], uv[3], cl[0], cl[3], uv[0], uv[3],
    };
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, v, sizeof v, &vb)) return;
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, s_ia.prog, &s_ia.lay, GFX_PRIM_TRIANGLES, G2D_PREMUL) : NULL;
    if (!pl) return;
    const f32 layers[4] = { d->layer_a, d->layer_b, d->mix, d->hue }, fx[4] = { d->desat, d->glow_radius, 0.0F, 0.0F };
    // straight tint and backdrop to premultiplied
    const f32 tint[4] = { d->tint[0] * d->tint[3], d->tint[1] * d->tint[3], d->tint[2] * d->tint[3], d->tint[3] };
    const f32 back[4] = { d->backdrop[0] * d->backdrop[3], d->backdrop[1] * d->backdrop[3], d->backdrop[2] * d->backdrop[3], d->backdrop[3] };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    gpu2d_set(&u, s_ia.prog, GFX_STAGE_FRAGMENT, "u_layers", layers, 16);
    gpu2d_set(&u, s_ia.prog, GFX_STAGE_FRAGMENT, "u_fx", fx, 16);
    gpu2d_set(&u, s_ia.prog, GFX_STAGE_FRAGMENT, "u_tint", tint, 16);
    gpu2d_set(&u, s_ia.prog, GFX_STAGE_FRAGMENT, "u_glow", d->glow, 16);
    gpu2d_set(&u, s_ia.prog, GFX_STAGE_FRAGMENT, "u_back", back, 16);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    int slot = gfx_program_sampler(s_ia.prog, GFX_STAGE_FRAGMENT, "u_tex");
    SDL_GPUTextureSamplerBinding tb = { a->tex, gfx_gpu_sampler(dev, true, true, false) };
    if (slot >= 0) SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &tb, 1);
    gpu2d_push(gfx_gpu_cmdbuf(dev), s_ia.prog, &u);
    SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    drawlog_draw("imgarray", 6, NULL, NULL, NULL);
}
#endif
