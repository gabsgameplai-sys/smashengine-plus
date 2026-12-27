// text_gpu.c — text.c's SDL_GPU half (text_gl.c is the GL one; docs/sdl_gpu_port.md phase 2a). The same GLSL body (tx_glsl), an
// R8 atlas texture kept as a CPU shadow so glyphs rasterized while a pass is open can be uploaded in one band before the flush's
// draw (a pass can't record copies), the flush's quads streamed through the vertex ring, one pipeline per blend mode.
// Modes that read what is under the text (overlay, soft light, difference: the CSS view only) read a COPY of the open pass's target
// (SDL_GPU can't sample the texture it renders to): the pass is split around a texture copy before each such group of quads.
#ifdef SM_GPU
#include <string.h>

#include "css_int.h"
#include "gfx_gpu2d.h"
#include "text_int.h"

static struct {
    GfxProgram *prog;
    GfxVertexLayout lay;
    SDL_GPUTexture *atlas;
    SDL_GPUTexture *dst;      // the copy of the target for the modes that read it
    u32 dst_w, dst_h;
    SDL_GPUTextureFormat dst_fmt;
    u8 *shadow;               // TX_ATLAS * TX_ATLAS
    s32 dirty0, dirty1;       // rows [dirty0, dirty1) differ from the texture (dirty0 >= dirty1: none)
    bool warned_nopass, warned_mode;
} G;

bool tx_gpu_init(void)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu2d_compile(dev, tx_glsl, "text", &G.prog)) return false;
    GfxVertexLayout *l = &G.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(TVert);
    l->nattrs = 3;
    l->attr[0].location = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[2].location = 2, l->attr[2].offset = 16, l->attr[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    gpu2d_warm(dev, G.prog, l, GFX_PRIM_TRIANGLES, 1u << G2D_ALPHA | 1u << G2D_ADD | 1u << G2D_MULTIPLY | 1u << G2D_SCREEN);
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = ci.height = TX_ATLAS, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    G.atlas = SDL_CreateGPUTexture(gfx_gpu_device(dev), &ci);
    G.shadow = calloc(TX_ATLAS, TX_ATLAS);
    if (!G.atlas || !G.shadow) {
        SDL_Log("text: atlas texture: %s", SDL_GetError());
        return false;
    }
    return true;
}

void tx_gpu_atlas_clear(void)
{
    if (!G.shadow) return;
    memset(G.shadow, 0, (size_t)TX_ATLAS * TX_ATLAS);
    G.dirty0 = 0, G.dirty1 = TX_ATLAS;
}

void tx_gpu_atlas_write(s32 x, s32 y, s32 w, s32 h, const u8 *px)
{
    if (!G.shadow) return;
    for (s32 r = 0; r < h; r++) memcpy(G.shadow + (size_t)(y + r) * TX_ATLAS + x, px + (size_t)r * w, (size_t)w);
    if (G.dirty0 >= G.dirty1) G.dirty0 = y, G.dirty1 = y + h;
    else {
        if (y < G.dirty0) G.dirty0 = y;
        if (y + h > G.dirty1) G.dirty1 = y + h;
    }
}

// Queue the dirty band of the atlas (whole rows). On a spent budget it stays dirty for the next flush.
static void atlas_sync(GfxDevice *dev)
{
    if (G.dirty0 >= G.dirty1) return;
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = G.atlas;
    r.y = (Uint32)G.dirty0, r.w = TX_ATLAS, r.h = (Uint32)(G.dirty1 - G.dirty0), r.d = 1;
    if (gfx_gpu_upload_texture(dev, &r, G.shadow + (size_t)G.dirty0 * TX_ATLAS, (size_t)TX_ATLAS * r.h)) G.dirty0 = G.dirty1 = 0;
}

static Gpu2DBlend blend_of(s32 m)
{
    switch (m) {
    case CSS_LOOK_BLEND_ADD: return G2D_ADD;
    case CSS_LOOK_BLEND_MULTIPLY: return G2D_MULTIPLY;
    case CSS_LOOK_BLEND_SCREEN: return G2D_SCREEN;
    default: return G2D_ALPHA;
    }
}

// A copy of the open pass's target (a pass split: the handle of the pass changes). NULL when it can't be had.
static SDL_GPUTexture *dst_copy(GfxDevice *dev)
{
    GfxTarget *t;
    if (!gfx_gpu_pass_active_target(dev, &t) || (t == gfx_screen_target(dev) && !gfx_gpu_screen_readable(dev))) return NULL;
    u32 w, h;
    gfx_target_size(t, &w, &h);
    const SDL_GPUTextureFormat f = t == gfx_screen_target(dev) ? gfx_gpu_screen_format(dev) : gfx_gpu_target_format(t);
    if (!G.dst || G.dst_w != w || G.dst_h != h || G.dst_fmt != f) {
        if (G.dst) SDL_ReleaseGPUTexture(gfx_gpu_device(dev), G.dst);
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = f;
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = w, ci.height = h, ci.layer_count_or_depth = 1, ci.num_levels = 1;
        G.dst = SDL_CreateGPUTexture(gfx_gpu_device(dev), &ci);
        G.dst_w = w, G.dst_h = h, G.dst_fmt = f;
        if (!G.dst) return NULL;
    }
    return gfx_gpu_copy_texture(dev, gfx_gpu_target_texture(t), G.dst, w, h) ? G.dst : NULL;
}

void tx_gpu_draw(const TVert *src, s32 nq, const s32 count[], f32 W, f32 H)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !G.prog || nq <= 0) return;
    if (!gfx_gpu_pass(dev)) {
        if (!G.warned_nopass) SDL_Log("text: no render pass is open; the text is not drawn");
        G.warned_nopass = true;
        return;
    }
    atlas_sync(dev);
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, src, (u32)nq * 6u * (u32)sizeof(TVert), &vb)) return;   // (also records the atlas copy; the pass was split)
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    if (!rp) return;
    const f32 xf[4] = { 2.0F / W, -2.0F / H, -1.0F, 1.0F };
    SDL_GPUCommandBuffer *cb = gfx_gpu_cmdbuf(dev);
    SDL_GPUTextureSamplerBinding tb[2] = { { G.atlas, gfx_gpu_sampler(dev, true, false, false) }, { G.atlas, gfx_gpu_sampler(dev, false, false, false) } };
    const int s_tex = gfx_program_sampler(G.prog, GFX_STAGE_FRAGMENT, "u_tex"), s_dst = gfx_program_sampler(G.prog, GFX_STAGE_FRAGMENT, "u_dst");
    for (s32 m = 0, first = 0; m < CSS_LOOK_BLEND_COUNT; first += count[m], m++) {
        if (!count[m]) continue;
        SDL_GPUTexture *dstt = NULL;
        if (m >= CSS_LOOK_BLEND_OVERLAY) {
            dstt = dst_copy(dev);
            if (!dstt && !G.warned_mode) {
                G.warned_mode = true;
                SDL_Log("text: gpu backend: blend mode %d needs a copy of the target, which this target can't give; drawn as normal", (int)m);
            }
            rp = gfx_gpu_pass(dev);   // (the copy split the pass)
            if (!rp) return;
        }
        SDL_GPUGraphicsPipeline *pl = gpu2d_pipeline(dev, G.prog, &G.lay, GFX_PRIM_TRIANGLES, blend_of(m));
        if (!pl) continue;
        s32 mode = m >= CSS_LOOK_BLEND_OVERLAY && !dstt ? CSS_LOOK_BLEND_NORMAL : m;
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        gpu2d_set(&u, G.prog, GFX_STAGE_VERTEX, "u_xf", xf, 16);
        gpu2d_set(&u, G.prog, GFX_STAGE_FRAGMENT, "u_mode", &mode, 4);
        SDL_BindGPUGraphicsPipeline(rp, pl);
        SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
        if (s_tex >= 0) SDL_BindGPUFragmentSamplers(rp, (Uint32)s_tex, &tb[0], 1);
        if (dstt) tb[1].texture = dstt;
        if (s_dst >= 0) SDL_BindGPUFragmentSamplers(rp, (Uint32)s_dst, &tb[1], 1);   // (read only with mode >= overlay; a valid texture is bound anyway)
        gpu2d_push(cb, G.prog, &u);
        SDL_DrawGPUPrimitives(rp, (Uint32)count[m] * 6u, 1, (Uint32)first * 6u, 0);
    }
}
#endif
