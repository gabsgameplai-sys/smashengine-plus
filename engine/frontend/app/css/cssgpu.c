// cssgpu.c — see cssgpu.h.
#ifdef SM_GPU
#include "cssgpu.h"
#include "drawlog.h"

#include <stdio.h>
#include <string.h>

static const char *const kCopyGLSL =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "#ifdef SRC_NATURAL\n"
    "  o = texture(u_src, vec2(v_uv.x, 1.0 - v_uv.y));   // a canvas or screen texture: row 0 is the top\n"
    "#else\n"
    "  o = texture(u_src, v_uv);                          // a target drawn with SM_RT_FLIP: GL's layout\n"
    "#endif\n"
    "}\n"
    "#endif\n";

bool mesh_gpu_set_flip(bool on);   // (mesh_gpu.c)

static struct {
    bool ready, mesh_flip, in_frame, want_hdr, canvas_hdr;
    GfxTarget *canvas;
    GfxTarget *out;   // the offscreen target the frame began inside (a studio's), NULL: the screen
    u32 w, h;
    CgProg blit;       // canvas -> screen (natural source, natural target)
    CgProg bd_first;   // canvas -> backdrop 0 (natural source, flipped target)
    CgProg bd_next;    // backdrop i -> i + 1 (flipped source, flipped target)
    GfxTarget *bd[3];
    u32 bd_w, bd_h;
    bool bd_have;
} C;

GfxDevice *cg_dev(void) { return gfx_gpu_current(); }

SDL_GPUTextureFormat cg_fmt(GfxFormat f) { return f == GFX_FMT_RGBA32F ? SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT : f == GFX_FMT_RGBA16F ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; }

bool cg_compile(CgProg *out, const char *src, bool rt_flip, const char *extra, const char *what)
{
    memset(out, 0, sizeof *out);
    char def[256];
    snprintf(def, sizeof def, "%s%s", rt_flip ? "#define SM_RT_FLIP 1\n" : "", extra ? extra : "");
    return gpu2d_compile_defs(cg_dev(), src, def, what, &out->p);
}

void cg_destroy(CgProg *p)
{
    if (p->p) gfx_program_destroy(gfx_gpu_device(cg_dev()), p->p);
    memset(p, 0, sizeof *p);
}

static GfxState state_of(CgMode m, SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth)
{
    GfxState s = gfx_state_default(color);
    s.prim = GFX_PRIM_TRIANGLES;
    s.depth_format = depth;
    switch (m) {
    case CG_PREMUL:
    case CG_DEPTH_PREMUL:
        s.blend = true;
        s.color_op = s.alpha_op = GFX_BO_ADD;
        s.src_color = s.src_alpha = GFX_BF_ONE;
        s.dst_color = s.dst_alpha = GFX_BF_ONE_MINUS_SRC_ALPHA;
        break;
    case CG_ONE_ONE:
        s.blend = true;
        s.color_op = s.alpha_op = GFX_BO_ADD;
        s.src_color = s.src_alpha = GFX_BF_ONE;
        s.dst_color = s.dst_alpha = GFX_BF_ONE;
        break;
    default: break;
    }
    if (m == CG_DEPTH || m == CG_DEPTH_PREMUL) {
        s.depth_test = true;
        s.depth_func = GFX_CMP_LESS;
        s.depth_write = m == CG_DEPTH;
    }
    if (m == CG_DEPTH_ALWAYS) s.depth_test = true, s.depth_func = GFX_CMP_ALWAYS, s.depth_write = true;
    return s;
}

SDL_GPUGraphicsPipeline *cg_pipeline(const CgProg *p, CgMode mode, SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth, bool sync)
{
    if (depth == SDL_GPU_TEXTUREFORMAT_INVALID && !sync) {   // (the canvas's pass carries depth now: a pipeline for the open pass's formats)
        SDL_GPUTextureFormat c, d;
        if (gfx_gpu_pass_formats(cg_dev(), &c, &d) && c == color) depth = d;
    }
    GfxState s = state_of(mode, color, depth);
    GfxPipelineCache *pc = gfx_gpu_pipelines(cg_dev());
    return sync ? gfx_pipeline_get_sync(pc, p->p, p->has_lay ? &p->lay : NULL, &s) : gfx_pipeline_get(pc, p->p, p->has_lay ? &p->lay : NULL, &s);
}

void cg_warm(const CgProg *p, CgMode mode, SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth)
{
    cg_pipeline(p, mode, color, depth, true);
    // the canvas (RGBA8) and the screen are drawn in passes with depth: their variants too
    if (depth == SDL_GPU_TEXTUREFORMAT_INVALID && (color == cg_fmt(GFX_FMT_RGBA8) || color == gfx_gpu_screen_format(cg_dev())))
        cg_pipeline(p, mode, color, gfx_gpu_depth_format(), true);
}

void cg_set(Gpu2DBlocks *u, const CgProg *p, const char *name, const void *data, u32 n)
{
    for (int s = 0; s < GFX_STAGE_COUNT; s++) gpu2d_set(u, p->p, (GfxStage)s, name, data, n);
}

bool cg_draw(const CgProg *p, SDL_GPUGraphicsPipeline *pl, const Gpu2DBlocks *u, const CgTex *t, int nt, const SDL_GPUBufferBinding *vb, u32 count)
{
    GfxDevice *dev = cg_dev();
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    if (!rp || !pl) return false;
    SDL_BindGPUGraphicsPipeline(rp, pl);
    if (vb) SDL_BindGPUVertexBuffers(rp, 0, vb, 1);
    for (int i = 0; i < nt; i++) {
        const int slot = gfx_program_sampler(p->p, GFX_STAGE_FRAGMENT, t[i].name);
        if (slot < 0 || !t[i].tex) continue;
        SDL_GPUTextureSamplerBinding b = { t[i].tex, gfx_gpu_sampler(dev, t[i].linear, t[i].mips, false) };
        SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &b, 1);
    }
    gpu2d_push(gfx_gpu_cmdbuf(dev), p->p, u);
    SDL_DrawGPUPrimitives(rp, count, 1, 0, 0);
    if (drawlog_armed()) {   // (the post chain and the select screen's draws: the samplers' names)
        char tx[96] = "";
        for (int i = 0; i < nt; i++)
            if (t[i].tex && strlen(tx) + strlen(t[i].name) + 2 < sizeof tx) strcat(tx, i ? "," : ""), strcat(tx, t[i].name);
        drawlog_draw("post", count, NULL, tx, NULL);
    }
    return true;
}

// ---- the canvas ----

GfxTarget *cg_canvas(void) { return C.canvas; }
u32 cg_canvas_w(void) { return C.w; }
u32 cg_canvas_h(void) { return C.h; }
bool cg_in_frame(void) { return C.in_frame; }

void cg_pass_end(void)
{
    GfxDevice *dev = cg_dev();
    if (dev && gfx_gpu_pass(dev)) gfx_pass_end(dev);
}

void cg_canvas_hdr(bool on) { C.want_hdr = on; }
bool cg_canvas_is_hdr(void) { return C.canvas && C.canvas_hdr && C.in_frame; }

bool cg_frame_begin(u32 w, u32 h)
{
    GfxDevice *dev = cg_dev();
    if (!dev || !C.ready || !w || !h) return false;
    C.out = gfx_gpu_pass_offscreen(dev);   // (a studio draws into a target: the canvas goes back there, not to the screen)
    cg_pass_end();
    if (!C.canvas || C.w != w || C.h != h || C.canvas_hdr != C.want_hdr) {
        if (C.canvas) gfx_target_destroy(dev, C.canvas);
        C.canvas_hdr = C.want_hdr;
        C.canvas = gfx_target_create(dev, w, h, C.want_hdr ? GFX_FMT_RGBA16F : GFX_FMT_RGBA8, true);   // (with depth: the live 3D fighters draw into it, mesh_gpu.c)
        C.w = w, C.h = h;
        if (!C.canvas) {   // (no canvas: the screen's pass comes back for the app's fallback)
            GfxPassDesc pd = { 0 };
            pd.no_depth = true;
            pd.target = C.out;
            gfx_pass_begin(dev, &pd);
            return false;
        }
    }
    C.in_frame = true;
    if (C.out) C.mesh_flip = mesh_gpu_set_flip(false);   // (the canvas is natural: the live fighters draw upright into it, the blit flips)
    return true;
}

bool cg_canvas_pass(bool clear, f32 r, f32 g, f32 b) { return cg_canvas_pass_rgba(clear, r, g, b, 1.0F); }

bool cg_canvas_pass_rgba(bool clear, f32 r, f32 g, f32 b, f32 a)
{
    GfxDevice *dev = cg_dev();
    if (!C.canvas) return false;
    GfxTarget *open;
    if (gfx_gpu_pass_active_target(dev, &open)) {
        if (open == C.canvas) return true;
        gfx_pass_end(dev);
    }
    GfxPassDesc pd = { 0 };
    pd.target = C.canvas;
    pd.depth_load = clear ? GFX_LOAD_CLEAR : GFX_LOAD_LOAD, pd.clear_depth = 1.0F;
    pd.keep_depth = true;   // (a text copy or a stream write splits the pass: a mesh scene's depth must survive it)
    if (clear) pd.color_load = GFX_LOAD_CLEAR, pd.clear_color[0] = r, pd.clear_color[1] = g, pd.clear_color[2] = b, pd.clear_color[3] = a;
    return gfx_pass_begin(dev, &pd);
}

static bool s_blit_alpha;
void cg_blit_alpha(bool on) { s_blit_alpha = on; }

// The canvas drawn onto the screen (opaque, or over what it holds with cg_blit_alpha): the screen's pass is left open.
static bool blit_open(bool blit)
{
    GfxDevice *dev = cg_dev();
    cg_pass_end();
    GfxPassDesc pd = { 0 };
    pd.no_depth = true;
    pd.target = C.out;
    if (!gfx_pass_begin(dev, &pd) || !blit) return false;
    SDL_GPUTextureFormat cf, df;
    if (!gfx_gpu_pass_formats(dev, &cf, &df)) return false;
    CgProg *prog = C.out ? &C.bd_first : &C.blit;   // (a studio's target is drawn flipped: SM_RT_FLIP)
    SDL_GPUGraphicsPipeline *pl = cg_pipeline(prog, s_blit_alpha && !C.out ? CG_PREMUL : CG_OPAQUE, cf, SDL_GPU_TEXTUREFORMAT_INVALID, false);
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    CgTex t = { "u_src", gfx_gpu_target_texture(C.canvas), false, false };
    return cg_draw(prog, pl, &u, &t, 1, NULL, 3);
}

// Mid-frame: the canvas as it is onto the screen, opaque, the screen's pass left open for what goes under the rest of the frame's layers
// (the stencil transition's lower layer); the canvas pass comes back with cg_canvas_pass.
void cg_blit_now(void)
{
    if (!C.in_frame) return;
    const bool a = s_blit_alpha;
    s_blit_alpha = false;
    blit_open(true);
    s_blit_alpha = a;
}

// The screen's pass again as main.c opens it at the frame's start (with depth, cleared to 1, kept): what draws after needs depth (the
// victory screen's 3D fighters after cssview_backdrop); cg_frame_end's pass has none.
void cg_screen_pass_depth(void)
{
    GfxDevice *dev = cg_dev();
    if (!dev) return;
    cg_pass_end();
    GfxPassDesc pd = { 0 };
    pd.target = C.out;
    pd.depth_load = GFX_LOAD_CLEAR;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    gfx_pass_begin(dev, &pd);
}

void cg_frame_end(bool blit)
{
    if (!C.in_frame) return;
    C.in_frame = false;
    blit_open(blit);
    if (C.out) mesh_gpu_set_flip(C.mesh_flip);
}

// ---- the rim light's backdrop ----

SDL_GPUTexture *cg_backdrop(void) { return C.bd_have && C.bd[2] ? gfx_gpu_target_texture(C.bd[2]) : NULL; }

void cg_capture_backdrop(void)
{
    GfxDevice *dev = cg_dev();
    if (!C.canvas) return;
    GfxTarget *open = NULL;
    const bool was_open = gfx_gpu_pass_active_target(dev, &open) && open == C.canvas;
    if (gfx_gpu_pass(dev)) gfx_pass_end(dev);
    if (C.bd_w != C.w || C.bd_h != C.h || !C.bd[0]) {
        for (int i = 0; i < 3; i++) {
            if (C.bd[i]) gfx_target_destroy(dev, C.bd[i]);
            const u32 bw = C.w >> (i + 1), bh = C.h >> (i + 1);
            C.bd[i] = gfx_target_create(dev, bw ? bw : 1, bh ? bh : 1, GFX_FMT_RGBA8, false);
        }
        C.bd_w = C.w, C.bd_h = C.h;
    }
    for (int i = 0; i < 3 && C.bd[i]; i++) {
        GfxPassDesc pd = { 0 };
        pd.target = C.bd[i];
        pd.color_load = GFX_LOAD_DONT_CARE;
        pd.no_depth = true;
        if (!gfx_pass_begin(dev, &pd)) break;
        const CgProg *pr = i ? &C.bd_next : &C.bd_first;
        SDL_GPUGraphicsPipeline *pl = cg_pipeline(pr, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID, false);
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        CgTex t = { "u_src", gfx_gpu_target_texture(i ? C.bd[i - 1] : C.canvas), true, false };
        cg_draw(pr, pl, &u, &t, 1, NULL, 3);
        gfx_pass_end(dev);
    }
    C.bd_have = true;
    if (was_open) cg_canvas_pass(false, 0, 0, 0);
}

typedef struct BG_T {
    SDL_GPUTexture *tex;
    u32 w, h;
    SDL_GPUTextureFormat fmt;
} BG_T;
static BG_T BG[4];

SDL_GPUTexture *cg_capture_bg_full(s32 slot)
{
    if (slot < 0 || slot > 3) return NULL;
    BG_T *b = &BG[slot];
    GfxDevice *dev = cg_dev();
    if (!dev || !C.canvas) return NULL;
    const SDL_GPUTextureFormat f = gfx_gpu_target_format(C.canvas);
    if (!b->tex || b->w != C.w || b->h != C.h || b->fmt != f) {
        if (b->tex) SDL_ReleaseGPUTexture(gfx_gpu_device(dev), b->tex);
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = f;
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = C.w, ci.height = C.h, ci.layer_count_or_depth = 1, ci.num_levels = 1;
        b->tex = SDL_CreateGPUTexture(gfx_gpu_device(dev), &ci);
        b->w = C.w, b->h = C.h, b->fmt = f;
        if (!b->tex) return NULL;
    }
    GfxTarget *open = NULL;
    const bool was_open = gfx_gpu_pass_active_target(dev, &open) && open == C.canvas;
    const bool ok = gfx_gpu_copy_texture(dev, gfx_gpu_target_texture(C.canvas), b->tex, C.w, C.h);
    if (was_open) cg_canvas_pass(false, 0, 0, 0);
    return ok ? b->tex : NULL;
}

// ---- init ----

bool cg_init(void)
{
    if (C.ready) return true;
    GfxDevice *dev = cg_dev();
    if (!dev) return false;
    if (!cg_compile(&C.blit, kCopyGLSL, false, "#define SRC_NATURAL 1\n", "css canvas blit") ||
        !cg_compile(&C.bd_first, kCopyGLSL, true, "#define SRC_NATURAL 1\n", "css backdrop first") || !cg_compile(&C.bd_next, kCopyGLSL, true, NULL, "css backdrop next"))
        return false;
    const SDL_GPUTextureFormat none = SDL_GPU_TEXTUREFORMAT_INVALID, rgba8 = cg_fmt(GFX_FMT_RGBA8), scr = gfx_gpu_screen_format(dev);
    cg_warm(&C.blit, CG_OPAQUE, scr, none);   // (in a headless run the screen is RGBA8 too: one pipeline)
    cg_warm(&C.blit, CG_PREMUL, scr, none);   // (the reveal's: the canvas with holes over the match)
    cg_warm(&C.bd_first, CG_OPAQUE, rgba8, none);
    cg_warm(&C.bd_next, CG_OPAQUE, rgba8, none);
    C.ready = true;
    return true;
}

void cg_shutdown(void)
{
    GfxDevice *dev = cg_dev();
    if (!dev || !C.ready) return;
    if (C.canvas) gfx_target_destroy(dev, C.canvas);
    for (int i = 0; i < 3; i++)
        if (C.bd[i]) gfx_target_destroy(dev, C.bd[i]);
    cg_destroy(&C.blit), cg_destroy(&C.bd_first), cg_destroy(&C.bd_next);
    memset(&C, 0, sizeof C);
}
#endif
