// bakedart_gpu.c — see bakedart_gpu.h. The composite and the downsample are bakedart.c's two GLSL bodies, compiled with SM_RT_FLIP (the
// scratch and the picture textures are sampled afterwards, so their memory is GL's: rows as the bake has them, v = 0 at row 0).
// The bake's layers are 1152 squares (three of them: over the ring's 16 MB slot), so a composite uploads them with
// gfx_gpu_upload_texture_now (its own transfer buffer, freed by SDL): composites are the cold path, one per budgeted step.
#ifdef SM_GPU
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakedart_gpu.h"
#include "cssgpu.h"

#define LUTS 8

static struct {
    bool ready;
    CgProg comp, down;
    GfxTarget *scratch;
    u32 sw, sh;
    SDL_GPUTexture *lay[3], *rfl, *rtab;
    SDL_GPUTexture *lut[LUTS], *lut_dummy;
    SDL_GPUTexture *mask;          // the pop-out's mask at the picture's size (bga_downsample)
    u32 mw, mh;
} G;

static GfxDevice *dev(void) { return cg_dev(); }
static SDL_GPUDevice *gd(void) { return gfx_gpu_device(dev()); }

bool bga_init(void)
{
    if (G.ready) return true;
    if (!dev()) return false;
    if (!cg_compile(&G.comp, ba_composite_glsl, true, NULL, "baked portraits") || !cg_compile(&G.down, ba_down_glsl, true, NULL, "baked portraits (downsample)")) return false;
    // the pipelines (program, mode, format): the composite and the downsample, each RGBA8 opaque: 2
    cg_warm(&G.comp, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.down, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_3D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = ci.height = ci.layer_count_or_depth = 1, ci.num_levels = 1;
    G.lut_dummy = SDL_CreateGPUTexture(gd(), &ci);
    const u8 z[4] = { 0, 0, 0, 255 };
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = G.lut_dummy, r.w = r.h = r.d = 1;
    if (!G.lut_dummy || !gfx_gpu_upload_texture_now(dev(), &r, z, sizeof z)) return false;
    G.ready = true;
    return true;
}

// A composite asked for in the middle of a frame (the picture is wanted by a tile being drawn) finds the canvas pass open, and its uploads
// (gfx_gpu_upload_texture_now) and its own passes can't run inside one: bga_suspend ends it, remembering it (a nested dummy pass on the device's
// pass stack), bga_resume brings it back as it was (colour and depth loaded). A no-op where no pass is open.
static GfxTarget *s_dummy;
bool bga_suspend(void)
{
    if (!gfx_gpu_pass(dev())) return false;
    if (!s_dummy) s_dummy = gfx_target_create(dev(), 1, 1, GFX_FMT_RGBA8, false);
    GfxPassDesc pd = { 0 };
    pd.target = s_dummy, pd.color_load = GFX_LOAD_DONT_CARE, pd.no_depth = true;
    if (!s_dummy || !gfx_gpu_pass_push(dev(), &pd)) return false;
    gfx_pass_end(dev());
    return true;
}

void bga_resume(void) { gfx_gpu_pass_pop(dev()); }

void bga_scratch_free(void)
{
    if (G.scratch) gfx_target_destroy(dev(), G.scratch);
    G.scratch = NULL;
    for (int i = 0; i < 3; i++)
        if (G.lay[i]) SDL_ReleaseGPUTexture(gd(), G.lay[i]), G.lay[i] = NULL;
    if (G.rfl) SDL_ReleaseGPUTexture(gd(), G.rfl), G.rfl = NULL;
    if (G.rtab) SDL_ReleaseGPUTexture(gd(), G.rtab), G.rtab = NULL;
    G.sw = G.sh = 0;
}

void bga_shutdown(void)
{
    if (!G.ready) return;
    bga_scratch_free();
    for (int i = 0; i < LUTS; i++)
        if (G.lut[i]) SDL_ReleaseGPUTexture(gd(), G.lut[i]);
    if (G.lut_dummy) SDL_ReleaseGPUTexture(gd(), G.lut_dummy);
    if (G.mask) SDL_ReleaseGPUTexture(gd(), G.mask);
    cg_destroy(&G.comp), cg_destroy(&G.down);
    memset(&G, 0, sizeof G);
}

static u32 levels_of(u32 w, u32 h)
{
    u32 l = 1;
    for (u32 n = w > h ? w : h; n > 1; n >>= 1) l++;
    return l;
}

uintptr_t bga_target(u32 w, u32 h) { return (uintptr_t)gfx_gpu_target_create_levels(dev(), w, h, GFX_FMT_RGBA8, levels_of(w, h)); }
void bga_target_free(uintptr_t t)
{
    if (t) gfx_target_destroy(dev(), (GfxTarget *)t);
}
uintptr_t bga_texture(uintptr_t t) { return t ? (uintptr_t)gfx_gpu_target_texture((GfxTarget *)t) : 0; }

// The picture uploads share the frame's upload slot (16 MB) with the frame's other uploads (the glyph atlas, the image arrays; the 2D
// vertex data has a ring of its own now, gfx_gpu_stream_write): a slot the pictures filled leaves those for the next frame. They leave this much.
#define BGA_UPLOAD_RESERVE ((u32)6 << 20)

bool bga_upload(uintptr_t t, u32 w, u32 h, const u8 *px)
{
    if (gfx_gpu_upload_remaining(dev()) < (u32)(w * h * 4u) + BGA_UPLOAD_RESERVE) return false;   // (the next frame: a picture still to come)
    SDL_GPUTexture *tex = gfx_gpu_target_texture((GfxTarget *)t);
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = tex, r.w = w, r.h = h, r.d = 1;
    if (!gfx_gpu_upload_texture(dev(), &r, px, (size_t)w * h * 4)) return false;
    return gfx_gpu_generate_mips(dev(), tex);
}

bool bga_read(uintptr_t t, u32 w, u32 h, u8 *dst)
{
    (void)w, (void)h;
    return gfx_target_read(dev(), (GfxTarget *)t, dst);
}

// bga_read waits for the GPU by submitting the frame's command buffer, and in a window that buffer holds the swapchain image: submitted
// mid-frame it is presented half drawn (a black frame), the rest of the frame drawing into an image already shown. The cell cache's reads
// in a frame go this way instead: the copy recorded in the frame's command buffer, collected once that has run (a frame or two later).
uintptr_t bga_read_start(uintptr_t t, u32 w, u32 h)
{
    GfxReadback *r = gfx_gpu_readback_create(dev(), w * h * 4u);
    if (!r) return 0;
    if (!gfx_gpu_readback_start(dev(), r, gfx_gpu_target_texture((GfxTarget *)t), w, h, 4)) {   // (a pass open: not now)
        gfx_gpu_readback_destroy(dev(), r);
        return 0;
    }
    return (uintptr_t)r;
}

bool bga_read_poll(uintptr_t r, u8 *dst, u32 size) { return gfx_gpu_readback_poll(dev(), (GfxReadback *)r, dst, size); }

void bga_read_free(uintptr_t r)
{
    if (r) gfx_gpu_readback_destroy(dev(), (GfxReadback *)r);
}

static SDL_GPUTexture *tex2d(u32 w, u32 h, SDL_GPUTextureFormat f)
{
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = f;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w, ci.height = h, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(gd(), &ci);
    if (!t) SDL_Log("bakedart: texture %ux%u: %s", w, h, SDL_GetError());
    return t;
}

bool bga_scratch(u32 w, u32 h)
{
    if (G.sw == w && G.sh == h && G.scratch) return true;
    bga_scratch_free();
    for (int k = 0; k < 3; k++) G.lay[k] = tex2d(w, h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    G.rfl = tex2d(256, 1, SDL_GPU_TEXTUREFORMAT_R8_UNORM);
    G.rtab = tex2d(512, 1, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT);
    G.scratch = gfx_gpu_target_create_levels(dev(), w, h, GFX_FMT_RGBA8, levels_of(w, h));
    G.sw = w, G.sh = h;
    return G.lay[0] && G.lay[1] && G.lay[2] && G.rfl && G.rtab && G.scratch;
}

void bga_lut(s32 game, const u8 *rgb)
{
    if (!G.ready || game < 0 || game >= LUTS || !rgb) return;
    if (!G.lut[game]) {
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_3D;
        ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = ci.height = ci.layer_count_or_depth = 16, ci.num_levels = 1;
        G.lut[game] = SDL_CreateGPUTexture(gd(), &ci);
        if (!G.lut[game]) return;
    }
    u8 px[16 * 16 * 16 * 4];
    for (int i = 0; i < 16 * 16 * 16; i++) px[i * 4] = rgb[i * 3], px[i * 4 + 1] = rgb[i * 3 + 1], px[i * 4 + 2] = rgb[i * 3 + 2], px[i * 4 + 3] = 255;
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = G.lut[game], r.w = r.h = r.d = 16;
    gfx_gpu_upload_texture_now(dev(), &r, px, sizeof px);
}

// A member by name; arrays of vec3 / vec4 take a 16-byte stride per element (std140).
static void setv(Gpu2DBlocks *u, const char *name, const void *data, u32 elem_bytes, u32 count)
{
    const GfxUniformMember *m = gfx_program_uniform(G.comp.p, GFX_STAGE_FRAGMENT, name);
    if (!m) return;
    for (u32 i = 0; i < count; i++) {
        const u32 off = m->offset + i * (count > 1 ? 16u : 0u);
        if (off + elem_bytes <= sizeof u->b[GFX_STAGE_FRAGMENT]) memcpy(u->b[GFX_STAGE_FRAGMENT] + off, (const u8 *)data + (size_t)i * elem_bytes, elem_bytes);
    }
}

u64 bga_upload_ns;

bool bga_composite(const BaComp *c)
{
    if (!G.ready || !bga_scratch(c->w, c->h)) return false;
    const SDL_GPUTextureFormat rgba8 = cg_fmt(GFX_FMT_RGBA8);
    // the layers, the flags and the region table (once per composite: the transfer buffers are SDL's, freed with the command buffer)
    const u8 *src[3] = { c->alb, c->nrm, c->aux };
    const u64 t0 = SDL_GetTicksNS();
    for (int k = 0; k < 3 && !c->again; k++) {
        SDL_GPUTextureRegion r;
        SDL_zero(r);
        r.texture = G.lay[k], r.w = c->w, r.h = c->h, r.d = 1;
        if (!gfx_gpu_upload_texture_now(dev(), &r, src[k], (size_t)c->w * c->h * 4)) return false;
    }
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = G.rfl, r.w = 256, r.h = 1, r.d = 1;
    if (!gfx_gpu_upload_texture_now(dev(), &r, c->rfl, 256)) return false;
    SDL_zero(r);
    r.texture = G.rtab, r.w = 512, r.h = 1, r.d = 1;
    if (!gfx_gpu_upload_texture_now(dev(), &r, c->rtab, 512 * 4 * sizeof(f32))) return false;
    bga_upload_ns += SDL_GetTicksNS() - t0;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    setv(&u, "u_nreg", &c->nreg, 4, 1), setv(&u, "u_gain", &c->gain, 4, 1);
    setv(&u, "u_kd", c->kd, 12, 1), setv(&u, "u_kc", c->kc, 12, 1), setv(&u, "u_fd", c->fd, 12, 1), setv(&u, "u_fc", c->fc, 12, 1);
    setv(&u, "u_sky", c->sky, 12, 1), setv(&u, "u_gnd", c->gnd, 12, 1), setv(&u, "u_rimc", c->rimc, 12, 1), setv(&u, "u_rimd", c->rimd, 8, 1);
    setv(&u, "u_p", c->p, 16, 1), setv(&u, "u_p2", c->p2, 16, 1), setv(&u, "u_p3", c->p3, 16, 1);
    setv(&u, "u_f2d", c->f2d, 12, 1), setv(&u, "u_f2c", c->f2c, 12, 1), setv(&u, "u_face", &c->face, 4, 1);
    setv(&u, "u_fbox", c->fbox, 16, 1), setv(&u, "u_ffd", &c->fbox[4], 4, 1);
    const BaGameU *g = &c->g;
    setv(&u, "u_gm", &g->gm, 4, 1);
    if (g->gm >= 0) {
        setv(&u, "u_gn", &g->gn, 4, 1), setv(&u, "u_gd", g->gd, 12, 4), setv(&u, "u_gc", g->gc, 12, 4), setv(&u, "u_gamb", g->gamb, 12, 1);
        setv(&u, "u_gsky", g->gsky, 12, 1), setv(&u, "u_ggnd", g->ggnd, 12, 1), setv(&u, "u_gfsky", g->gfsky, 12, 1), setv(&u, "u_gfgnd", g->gfgnd, 12, 1);
        setv(&u, "u_gup", g->gup, 12, 1), setv(&u, "u_gsh", g->gsh, 16, 3), setv(&u, "u_gsrim", g->gsrim, 16, 1), setv(&u, "u_gcl", &g->gcl, 4, 1);
        setv(&u, "u_glut", &g->glut, 4, 1), setv(&u, "u_lon", &g->lon, 4, 1), setv(&u, "u_lkg", g->lkg, 16, 1), setv(&u, "u_lkh", g->lkh, 16, 1);
        setv(&u, "u_lkw", g->lkw, 12, 1), setv(&u, "u_lkl", g->lkl, 16, 1), setv(&u, "u_lkr", g->lkr, 12, 1), setv(&u, "u_lku", g->lku, 8, 1);
    }
    SDL_GPUTexture *lut = g->gm >= 0 && g->glut && g->lut_game >= 0 && g->lut_game < LUTS && G.lut[g->lut_game] ? G.lut[g->lut_game] : G.lut_dummy;
    CgTex tx[6] = { { "u_alb", G.lay[0], false, false }, { "u_nrm", G.lay[1], false, false }, { "u_aux", G.lay[2], false, false },
                    { "u_rfl", G.rfl, false, false }, { "u_rtab", G.rtab, false, false }, { "u_lut3", lut, true, false } };
    GfxPassDesc pd = { 0 };
    pd.target = G.scratch, pd.color_load = GFX_LOAD_DONT_CARE, pd.no_depth = true;
    if (!gfx_pass_begin(dev(), &pd)) return false;
    cg_draw(&G.comp, cg_pipeline(&G.comp, CG_OPAQUE, rgba8, SDL_GPU_TEXTUREFORMAT_INVALID, false), &u, tx, 6, NULL, 3);
    gfx_pass_end(dev());
    return gfx_gpu_generate_mips(dev(), gfx_gpu_target_texture(G.scratch));
}

bool bga_downsample(uintptr_t dst, u32 w, u32 h, const f32 r[4], f32 backdrop, const f32 bgp[3], const f32 ol[4], const u8 *mask)
{
    if (!G.ready || !G.scratch || !dst) return false;
    if (mask) {   // the pop-out's mask, at the picture's size
        if (!G.mask || G.mw != w || G.mh != h) {
            if (G.mask) SDL_ReleaseGPUTexture(gd(), G.mask);
            G.mask = tex2d(w, h, SDL_GPU_TEXTUREFORMAT_R8_UNORM), G.mw = w, G.mh = h;
            if (!G.mask) return false;
        }
        SDL_GPUTextureRegion mr;
        SDL_zero(mr);
        mr.texture = G.mask, mr.w = w, mr.h = h, mr.d = 1;
        if (!gfx_gpu_upload_texture_now(dev(), &mr, mask, (size_t)w * h)) return false;
    }
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 dsz[2] = { (f32)w, (f32)h }, mk = mask ? 1.0F : 0.0F;
    cg_set(&u, &G.down, "u_r", r, 16), cg_set(&u, &G.down, "u_dst", dsz, 8), cg_set(&u, &G.down, "u_bg", &backdrop, 4);
    cg_set(&u, &G.down, "u_bgp", bgp, 12), cg_set(&u, &G.down, "u_ol", ol, 16), cg_set(&u, &G.down, "u_mk", &mk, 4);
    CgTex t[2] = { { "u_src", gfx_gpu_target_texture(G.scratch), true, true }, { "u_mask", mask ? G.mask : G.rfl, false, false } };
    GfxPassDesc pd = { 0 };
    pd.target = (GfxTarget *)dst, pd.color_load = GFX_LOAD_DONT_CARE, pd.no_depth = true;
    if (!gfx_pass_begin(dev(), &pd)) return false;
    cg_draw(&G.down, cg_pipeline(&G.down, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID, false), &u, t, 2, NULL, 3);
    gfx_pass_end(dev());
    return gfx_gpu_generate_mips(dev(), gfx_gpu_target_texture((GfxTarget *)dst));
}
#endif
