// draw_gpu.c — draw.c's portrait compositing on SDL_GPU: the same GLSL body (dr_portrait_glsl), one pipeline (premultiplied, into the
// canvas), the fan streamed through the vertex ring (draw.c's batches are one texture each).
#ifdef SM_GPU
#include <stddef.h>
#include <string.h>

#include "cssgpu.h"
#include "draw_gpu.h"

// The blend batch's shader (dg_blend): the colour c of the corner over the canvas's copy d (natural rows: v = y / H), blended by u_mode
// (look.h CSS_ROSTER_BM_*), laid over at the corner's alpha (premultiplied out). hue/color/luminosity/saturation: the W3C compositing
// spec's non-separable modes; soft light: its formula. With a mask (u_mrect's width > 0: dr_blend_image) the colour is the corner's times the
// picture's at the pixel (u_mask over the rect u_mrect, pixels; straight or premultiplied alpha, u_mpre) and its alpha the corner's times
// the picture's.
static const char *const kBlendGLSL =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec4 a_col;\n"
    "uniform vec4 u_xf;\n"
    "out vec2 v_pos;\n"
    "out vec4 v_col;\n"
    "void main() { v_pos = a_pos; v_col = a_col; gl_Position = vec4(a_pos * u_xf.xy + u_xf.zw, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_pos;\n"
    "in vec4 v_col;\n"
    "uniform sampler2D u_dst;\n"
    "uniform vec2 u_scr;\n"
    "uniform float u_mode;\n"
    "uniform sampler2D u_mask;\n"
    "uniform vec4 u_mrect;\n"
    "uniform float u_mpre;\n"
    "layout(location = 0) out vec4 o;\n"
    "float lum(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }\n"
    "vec3 clipc(vec3 c) {\n"
    "  float l = lum(c), n = min(c.r, min(c.g, c.b)), x = max(c.r, max(c.g, c.b));\n"
    "  if (n < 0.0) c = l + (c - l) * l / max(l - n, 1e-5);\n"
    "  if (x > 1.0) c = l + (c - l) * (1.0 - l) / max(x - l, 1e-5);\n"
    "  return c;\n"
    "}\n"
    "vec3 setlum(vec3 c, float l) { return clipc(c + (l - lum(c))); }\n"
    "float sat(vec3 c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }\n"
    "vec3 setsat(vec3 c, float s) {\n"
    "  float n = min(c.r, min(c.g, c.b)), x = max(c.r, max(c.g, c.b));\n"
    "  return x > n ? (c - n) * s / (x - n) : vec3(0.0);\n"
    "}\n"
    "vec3 softl(vec3 d, vec3 c) {\n"
    "  vec3 dd = mix(((16.0 * d - 12.0) * d + 4.0) * d, sqrt(d), step(0.25, d));\n"
    "  return mix(d - (1.0 - 2.0 * c) * d * (1.0 - d), d + (2.0 * c - 1.0) * (dd - d), step(0.5, c));\n"
    "}\n"
    "vec3 hardl(vec3 d, vec3 c) { return mix(2.0 * d * c, 1.0 - 2.0 * (1.0 - d) * (1.0 - c), step(0.5, c)); }\n"
    "void main() {\n"
    "  vec3 d = texture(u_dst, v_pos / u_scr).rgb, c = v_col.rgb;\n"
    "  float a = v_col.a;\n"
    "  if (u_mrect.z > 0.0) {\n"
    "    vec4 t = texture(u_mask, (v_pos - u_mrect.xy) / u_mrect.zw);\n"
    "    c *= u_mpre > 0.5 ? t.rgb / max(t.a, 1e-4) : t.rgb;\n"
    "    a *= t.a;\n"
    "  }\n"
    "  vec3 r = c;\n"
    "  int m = int(u_mode + 0.5);\n"
    "  if (m == 1) r = setlum(setsat(c, sat(d)), lum(d));\n"
    "  else if (m == 2) r = setlum(c, lum(d));\n"
    "  else if (m == 3) r = setlum(d, lum(c));\n"
    "  else if (m == 4) r = setlum(setsat(d, sat(c)), lum(d));\n"
    "  else if (m == 5) r = d * c;\n"
    "  else if (m == 6) r = 1.0 - (1.0 - d) * (1.0 - c);\n"
    "  else if (m == 7) r = hardl(c, d);   // overlay: hard light with the layers swapped\n"
    "  else if (m == 8) r = softl(d, c);\n"
    "  else if (m == 9) r = hardl(d, c);\n"
    "  else if (m == 10) r = min(d + c, 1.0);\n"
    "  else if (m == 11) r = abs(d - c);\n"
    "  o = vec4(clamp(r, 0.0, 1.0) * a, a);   // premultiplied: r over d at the corner's alpha\n"
    "}\n"
    "#endif\n";

static struct {
    CgProg blend;
    bool blend_tried, blend_ok;
    CgProg prog;
    SDL_GPUTexture *blank;   // 1x1 transparent black: the backdrop before the first capture
    bool ready, warned_array, warned_nopass;
} G;

bool dg_init(void)
{
    if (G.ready) return true;
    GfxDevice *dev = cg_dev();
    if (!dev || !cg_compile(&G.prog, dr_portrait_glsl, false, NULL, "css portraits")) return false;
    GfxVertexLayout *l = &G.prog.lay;
    G.prog.has_lay = true;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(PVert);
    l->nattrs = 4;
    l->attr[0].location = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[1].location = 1, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    l->attr[2].location = 2, l->attr[2].offset = 16, l->attr[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    l->attr[3].location = 3, l->attr[3].offset = 32, l->attr[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    gpu2d_warm(dev, G.prog.p, l, GFX_PRIM_TRIANGLES, 1u << G2D_PREMUL);
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = ci.height = 1, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    G.blank = SDL_CreateGPUTexture(gfx_gpu_device(dev), &ci);
    const u8 z[4] = { 0, 0, 0, 0 };
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = G.blank, r.w = r.h = 1, r.d = 1;
    if (G.blank) gfx_gpu_upload_texture_now(dev, &r, z, sizeof z);
    G.ready = G.blank != NULL;
    return G.ready;
}

void dg_flush(const PVert *v, s32 n, const DrTex *t, const DrComposite *c, f32 W, f32 H)
{
    GfxDevice *dev = cg_dev();
    if (!G.ready || n <= 0 || !t->tex) return;
    if (t->array) {
        if (!G.warned_array) SDL_Log("css portraits: gpu backend: a texture array portrait needs the mesh renderer's art; skipped");
        G.warned_array = true;
        return;
    }
    if (!gfx_gpu_pass(dev)) {
        if (!G.warned_nopass) SDL_Log("css portraits: no render pass is open; the portraits are not drawn");
        G.warned_nopass = true;
        return;
    }
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, v, (u32)n * (u32)sizeof(PVert), &vb)) return;
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, G.prog.p, &G.prog.lay, GFX_PRIM_TRIANGLES, G2D_PREMUL) : NULL;
    if (!pl) return;
    SDL_GPUTexture *bd = cg_backdrop();
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 xf[4] = { 2.0F / W, -2.0F / H, -1.0F, 1.0F }, scr[2] = { W, H }, comp[3] = { c->rim, c->grade, c->duo };
    const f32 levels[4] = { c->black, c->white, c->gamma, 0.0F }, bc[2] = { c->bright, c->contrast }, ish[3] = { c->ishadow, c->ishadow_size, c->ishadow_tint };
    const f32 bdon = bd ? 1.0F : 0.0F, premul = t->premul ? 1.0F : 0.0F;
    cg_set(&u, &G.prog, "u_xf", xf, 16), cg_set(&u, &G.prog, "u_scr", scr, 8), cg_set(&u, &G.prog, "u_comp", comp, 12);
    cg_set(&u, &G.prog, "u_dark", c->dark, 12), cg_set(&u, &G.prog, "u_mid", c->mid, 12), cg_set(&u, &G.prog, "u_bright", c->bright_col, 12);
    cg_set(&u, &G.prog, "u_levels", levels, 16), cg_set(&u, &G.prog, "u_bc", bc, 8), cg_set(&u, &G.prog, "u_ishadow", ish, 12);
    const f32 shd[4] = { c->shadow_size, c->shadow_dx, c->shadow_dy, c->rim_px };
    cg_set(&u, &G.prog, "u_shadow", shd, 16), cg_set(&u, &G.prog, "u_shcol", c->shadow_col, 12), cg_set(&u, &G.prog, "u_rimc", c->rim_col, 16);
    cg_set(&u, &G.prog, "u_ishcol", c->ishadow_col, 12), cg_set(&u, &G.prog, "u_bdon", &bdon, 4), cg_set(&u, &G.prog, "u_premul", &premul, 4);
    CgTex tx[2] = { { "u_tex", (SDL_GPUTexture *)t->tex, true, true }, { "u_bd", bd ? bd : G.blank, true, false } };
    cg_draw(&G.prog, pl, &u, tx, 2, &vb, (u32)n);
}

bool dg_blend(const UiVert *v, s32 n, s32 mode, f32 W, f32 H, const DrTex *mask, const f32 mrect[4])
{
    if (mask && (mask->array || !mask->tex)) return false;   // (a texture array's layer: not here)
    if (!G.ready && !dg_init()) return false;   // (G.blank: the mask unit's texture without one)
    GfxDevice *dev = cg_dev();
    if (!dev || n <= 0) return false;
    if (!G.blend_tried) {   // (built at the first use: only a look with a blend mode past normal needs it)
        G.blend_tried = true;
        if (cg_compile(&G.blend, kBlendGLSL, false, NULL, "css blend batch")) {
            GfxVertexLayout *l = &G.blend.lay;
            G.blend.has_lay = true;
            l->nbuffers = 1;
            l->buffer[0].pitch = sizeof(UiVert);
            l->nattrs = 2;
            l->attr[0].location = 0, l->attr[0].offset = 0, l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
            l->attr[1].location = 1, l->attr[1].offset = 8, l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
            gpu2d_warm(dev, G.blend.p, l, GFX_PRIM_TRIANGLES, 1u << G2D_PREMUL);
            G.blend_ok = true;
        } else {
            SDL_Log("css blend batch: no program; the roster region's blend modes draw as normal");
        }
    }
    if (!G.blend_ok || !gfx_gpu_pass(dev)) return false;
    SDL_GPUTexture *dst = cg_capture_bg_full(3);   // (the canvas so far; the pass is split around the copy)
    if (!dst) return false;
    SDL_GPUBufferBinding vb;
    if (!gfx_gpu_stream_write(dev, v, (u32)n * (u32)sizeof(UiVert), &vb)) return false;
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUGraphicsPipeline *pl = rp ? gpu2d_pipeline(dev, G.blend.p, &G.blend.lay, GFX_PRIM_TRIANGLES, G2D_PREMUL) : NULL;
    if (!pl) return false;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 xf[4] = { 2.0F / W, -2.0F / H, -1.0F, 1.0F }, scr[2] = { W, H }, m = (f32)mode;
    const f32 mr[4] = { mask ? mrect[0] : 0.0F, mask ? mrect[1] : 0.0F, mask ? mrect[2] : 0.0F, mask ? mrect[3] : 0.0F }, mpre = mask && mask->premul ? 1.0F : 0.0F;
    cg_set(&u, &G.blend, "u_xf", xf, 16), cg_set(&u, &G.blend, "u_scr", scr, 8), cg_set(&u, &G.blend, "u_mode", &m, 4);
    cg_set(&u, &G.blend, "u_mrect", mr, 16), cg_set(&u, &G.blend, "u_mpre", &mpre, 4);
    CgTex tx[2] = { { "u_dst", dst, false, false }, { "u_mask", mask ? (SDL_GPUTexture *)mask->tex : G.blank, true, false } };
    return cg_draw(&G.blend, pl, &u, tx, 2, &vb, (u32)n);
}
#endif
