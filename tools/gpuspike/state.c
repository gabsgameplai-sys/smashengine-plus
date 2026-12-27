// Q6: the state and features the engine's GL code relies on, each VERIFIED by drawing into a tiny offscreen target
// and reading the pixels back. Shaders are Vulkan GLSL run through the same chain as chain.c (glslang -> spirv-cross MSL).
//   state [blend|depth|bias|cull|orient|scissor|sampler|uniform|vertex|storage|formats|limits]   (default: all)
#include "common.h"
#include <math.h>

static SDL_GPUDevice *D;

// ---------------------------------------------------------------- shaders
static const char *kVertSrc =
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 0) out vec2 v_uv;\n"
    "layout(std140, set = 1, binding = 0) uniform V { vec4 u_vz; };\n"   // x: z, y: x mirror (winding), z: z slope over x
    "void main() { v_uv = a_pos.xy * 0.5 + 0.5; gl_Position = vec4(a_pos.x * u_vz.y, a_pos.y, u_vz.x + u_vz.z * a_pos.x, 1.0); }\n";
static const char *kFragSrc =
    "layout(location = 0) out vec4 o_col;\n"
    "layout(std140, set = 3, binding = 0) uniform F { vec4 u_col; };\n"
    "void main() { o_col = u_col; }\n";
static const char *kFragTex =
    "layout(location = 0) in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_col;\n"
    "layout(set = 2, binding = 0) uniform sampler2D u_tex;\n"
    "layout(std140, set = 3, binding = 0) uniform F { vec4 u_uv; };\n"
    "void main() { o_col = texture(u_tex, u_uv.xy); }\n";
// std140 layout probe: arrays of vec3 / ivec4 / float, a mat4, an int
static const char *kFragStd =
    "layout(location = 0) out vec4 o_col;\n"
    "layout(std140, set = 3, binding = 0) uniform F { vec3 a[2]; ivec4 b[3]; mat4 m; int n; float f[3]; };\n"
    "void main() { o_col = vec4(a[1].y + float(n) / 10.0, float(b[2].z) / 100.0, m[1][2], f[2]); }\n";
// vertex formats: ubyte4n colour, ushort2 -> float bone, byte4 normal (not normalised), plus an indexed quad
static const char *kVertFmt =
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec4 a_col;\n"
    "layout(location = 2) in float a_bone;\n"
    "layout(location = 3) in vec4 a_nrm;\n"
    "layout(location = 0) out vec4 v_c;\n"
    "void main() { v_c = vec4(a_col.r, a_bone / 10.0, a_nrm.y / 127.0, a_col.g); gl_Position = vec4(a_pos, 1.0); }\n";
static const char *kFragVary =
    "layout(location = 0) in vec4 v_c;\n"
    "layout(location = 0) out vec4 o_col;\n"
    "void main() { o_col = v_c; }\n";
// vertex-stage storage buffer and vertex-stage texelFetch of an RGBA32F texture
static const char *kVertStore =
    "layout(location = 0) out vec4 v_c;\n"
    "layout(std430, set = 0, binding = 1) readonly buffer B { vec4 d[]; };\n"
    "layout(set = 0, binding = 0) uniform sampler2D u_pal;   // (SDL_GPU: set 0 = samplers, then storage textures, then storage buffers, binding numbers running on)\n"
    "void main() {\n"
    "    vec2 p[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));\n"
    "    v_c = vec4(d[1].x, texelFetch(u_pal, ivec2(1, 0), 0).y, d[2].w, texelFetch(u_pal, ivec2(0, 0), 0).x);\n"
    "    gl_Position = vec4(p[gl_VertexIndex], 0.5, 1.0);\n"
    "}\n";

typedef struct { SDL_GPUShader *s; SDL_ShaderCross_GraphicsShaderResourceInfo ri; } Sh;

static Sh mk(const char *src, int frag)
{
    Sh r = {0};
    size_t nw; SpkGlTimes tm;
    unsigned *spv = spk_glsl_to_spv(src, frag, 0, 0, &tm, &nw, NULL, NULL);
    if (!spv) { fprintf(stderr, "shader compile failed\n"); exit(1); }
    SDL_ShaderCross_GraphicsShaderMetadata *md = SDL_ShaderCross_ReflectGraphicsSPIRV((const Uint8 *)spv, nw * 4, 0);
    r.ri = md->resource_info; SDL_free(md);
    char *msl = spk_spv_to_msl(spv, nw, frag, NULL, NULL);
    r.s = spk_msl_shader(D, msl, frag, &r.ri, NULL);
    if (!r.s) exit(1);
    SDL_free(msl); free(spv);
    return r;
}

// ---------------------------------------------------------------- pipeline spec
typedef struct {
    SDL_GPUShader *vs, *fs; int layout;   // 0: float3; 1: formats test
    SDL_GPUColorTargetBlendState blend; SDL_GPUTextureFormat cfmt;
    bool depth_test, depth_write; SDL_GPUCompareOp func; SDL_GPUTextureFormat dfmt;
    SDL_GPUCullMode cull; SDL_GPUFrontFace front; float bias_c, bias_s; bool bias_on;
} PS;

static SDL_GPUGraphicsPipeline *mkpipe(const PS *s)
{
    SDL_GPUVertexBufferDescription vb = {0}; SDL_GPUVertexAttribute at[4]; memset(at, 0, sizeof at); int na = 0;
    if (s->layout == 0) {
        vb.pitch = 12; at[na++] = (SDL_GPUVertexAttribute){ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0 };
    } else {
        vb.pitch = 24;
        at[na++] = (SDL_GPUVertexAttribute){ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0 };
        at[na++] = (SDL_GPUVertexAttribute){ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 12 };
        at[na++] = (SDL_GPUVertexAttribute){ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_USHORT2, 16 };
        at[na++] = (SDL_GPUVertexAttribute){ 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4, 20 };
    }
    SDL_GPUColorTargetDescription ctd = {0}; ctd.format = s->cfmt; ctd.blend_state = s->blend;
    SDL_GPUGraphicsPipelineCreateInfo pi = {0};
    pi.vertex_shader = s->vs; pi.fragment_shader = s->fs;
    pi.vertex_input_state.vertex_buffer_descriptions = &vb; pi.vertex_input_state.num_vertex_buffers = s->vs ? 1 : 0;
    pi.vertex_input_state.vertex_attributes = at; pi.vertex_input_state.num_vertex_attributes = (Uint32)na;
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; pi.rasterizer_state.cull_mode = s->cull; pi.rasterizer_state.front_face = s->front;
    pi.rasterizer_state.enable_depth_bias = s->bias_on; pi.rasterizer_state.depth_bias_constant_factor = s->bias_c; pi.rasterizer_state.depth_bias_slope_factor = s->bias_s;
    pi.rasterizer_state.enable_depth_clip = true;
    pi.depth_stencil_state.enable_depth_test = s->depth_test; pi.depth_stencil_state.enable_depth_write = s->depth_write; pi.depth_stencil_state.compare_op = s->func;
    pi.target_info.color_target_descriptions = &ctd; pi.target_info.num_color_targets = 1;
    pi.target_info.depth_stencil_format = s->dfmt; pi.target_info.has_depth_stencil_target = s->dfmt != SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(D, &pi);
    if (!p) fprintf(stderr, "pipeline: %s\n", SDL_GetError());
    return p;
}

static PS base(Sh vs, Sh fs)
{
    PS s = {0}; s.vs = vs.s; s.fs = fs.s; s.cfmt = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; s.dfmt = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    s.func = SDL_GPU_COMPAREOP_ALWAYS; s.cull = SDL_GPU_CULLMODE_NONE; s.front = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    return s;
}

// ---------------------------------------------------------------- drawing helpers
static SDL_GPUBuffer *g_tri, *g_vfmt, *g_quad_vb, *g_quad_ib16, *g_quad_ib32;

static SDL_GPUBuffer *mkbuf(SDL_GPUBufferUsageFlags usage, const void *data, Uint32 size)
{
    SDL_GPUBufferCreateInfo bci = { usage, size, 0 };
    SDL_GPUBuffer *b = SDL_CreateGPUBuffer(D, &bci);
    SDL_GPUTransferBufferCreateInfo tbi = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size, 0 };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(D, &tbi);
    void *m = SDL_MapGPUTransferBuffer(D, tb, false); memcpy(m, data, size); SDL_UnmapGPUTransferBuffer(D, tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(D); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTransferBufferLocation src = { tb, 0 }; SDL_GPUBufferRegion dst = { b, 0, size }; SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb); SDL_WaitForGPUFences(D, true, &f, 1); SDL_ReleaseGPUFence(D, f);
    SDL_ReleaseGPUTransferBuffer(D, tb);
    return b;
}

static SDL_GPUTexture *mktex2d(int w, int h, SDL_GPUTextureFormat fmt, const void *px, int bpp)
{
    SDL_GPUTextureCreateInfo tci = {0}; tci.type = SDL_GPU_TEXTURETYPE_2D; tci.format = fmt; tci.width = (Uint32)w; tci.height = (Uint32)h;
    tci.layer_count_or_depth = 1; tci.num_levels = 1; tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(D, &tci);
    SDL_GPUTransferBufferCreateInfo tbi = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, (Uint32)(w * h * bpp), 0 };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(D, &tbi);
    void *m = SDL_MapGPUTransferBuffer(D, tb, false); memcpy(m, px, (size_t)w * h * bpp); SDL_UnmapGPUTransferBuffer(D, tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(D); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureTransferInfo ti = { tb, 0, (Uint32)w, (Uint32)h }; SDL_GPUTextureRegion r = {0}; r.texture = t; r.w = (Uint32)w; r.h = (Uint32)h; r.d = 1;
    SDL_UploadToGPUTexture(cp, &ti, &r, false);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb); SDL_WaitForGPUFences(D, true, &f, 1); SDL_ReleaseGPUFence(D, f);
    SDL_ReleaseGPUTransferBuffer(D, tb);
    return t;
}

typedef struct { SDL_GPUCommandBuffer *cb; SDL_GPURenderPass *rp; SpkRT rt; int w, h; } Pass;

static Pass begin(int w, int h, SDL_GPUTextureFormat cf, SDL_FColor clear, bool depth)
{
    Pass p = {0}; p.w = w; p.h = h;
    p.rt = spk_rt(D, w, h, cf, depth ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT : SDL_GPU_TEXTUREFORMAT_INVALID);
    p.cb = SDL_AcquireGPUCommandBuffer(D);
    SDL_GPUColorTargetInfo ct = {0}; ct.texture = p.rt.col; ct.clear_color = clear; ct.load_op = SDL_GPU_LOADOP_CLEAR; ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo dt = {0}; dt.texture = p.rt.dep; dt.clear_depth = 1.0f; dt.load_op = SDL_GPU_LOADOP_CLEAR; dt.store_op = SDL_GPU_STOREOP_STORE;
    dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE; dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    p.rp = SDL_BeginGPURenderPass(p.cb, &ct, 1, depth ? &dt : NULL);
    return p;
}

// one full-viewport triangle into the cell (cx, cy, cw, ch); vz: z, mirror (+-1), slope
static void cell(Pass *p, int cx, int cy, int cw, int ch, float z, float mirror, float slope, const float col[4])
{
    SDL_GPUViewport vp = { (float)cx, (float)cy, (float)cw, (float)ch, 0.0f, 1.0f };
    SDL_SetGPUViewport(p->rp, &vp);
    SDL_Rect sc = { cx, cy, cw, ch }; SDL_SetGPUScissor(p->rp, &sc);
    float vz[4] = { z, mirror, slope, 0 };
    SDL_PushGPUVertexUniformData(p->cb, 0, vz, 16);
    SDL_PushGPUFragmentUniformData(p->cb, 0, col, 16);
    SDL_DrawGPUPrimitives(p->rp, 3, 1, 0, 0);
}

static Uint8 *finish(Pass *p)
{
    SDL_EndGPURenderPass(p->rp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(p->cb); SDL_WaitForGPUFences(D, true, &f, 1); SDL_ReleaseGPUFence(D, f);
    Uint8 *px = spk_readback(D, p->rt.col, p->w, p->h, 4, NULL);
    SDL_ReleaseGPUTexture(D, p->rt.col); if (p->rt.dep) SDL_ReleaseGPUTexture(D, p->rt.dep);
    return px;
}

static void bind_tri(Pass *p, SDL_GPUGraphicsPipeline *pl)
{
    SDL_BindGPUGraphicsPipeline(p->rp, pl);
    SDL_GPUBufferBinding bb = { g_tri, 0 }; SDL_BindGPUVertexBuffers(p->rp, 0, &bb, 1);
}

static int near8(int a, double e) { return fabs(a - e * 255.0) <= 1.51; }

// ---------------------------------------------------------------- T1 blend
static double bf(int f, int ch, const double s[4], const double d[4], const double c[4])
{
    int a = ch == 3;
    switch (f) {
    case SDL_GPU_BLENDFACTOR_ZERO: return 0;
    case SDL_GPU_BLENDFACTOR_ONE: return 1;
    case SDL_GPU_BLENDFACTOR_SRC_COLOR: return a ? s[3] : s[ch];
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR: return 1 - (a ? s[3] : s[ch]);
    case SDL_GPU_BLENDFACTOR_DST_COLOR: return a ? d[3] : d[ch];
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR: return 1 - (a ? d[3] : d[ch]);
    case SDL_GPU_BLENDFACTOR_SRC_ALPHA: return s[3];
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case SDL_GPU_BLENDFACTOR_DST_ALPHA: return d[3];
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    case SDL_GPU_BLENDFACTOR_CONSTANT_COLOR: return a ? c[3] : c[ch];
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR: return 1 - (a ? c[3] : c[ch]);
    case SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE: { double m = s[3] < 1 - d[3] ? s[3] : 1 - d[3]; return a ? 1 : m; }
    }
    return 0;
}

static void test_blend(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragSrc, 1);
    const double Cs[4] = { 0.2, 0.7, 0.4, 0.8 }, Cd[4] = { 0.6, 0.3, 0.9, 0.5 }, Cc[4] = { 0.1, 0.5, 0.9, 0.3 };
    const float cs[4] = { 0.2f, 0.7f, 0.4f, 0.8f };
    Pass p = begin(13, 13, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0.6f, 0.3f, 0.9f, 0.5f }, false);
    SDL_GPUGraphicsPipeline *pl[14][14] = {{0}};
    double t0 = spk_ms(); int np = 0;
    for (int s = 1; s <= 13; s++)
        for (int d = 1; d <= 12; d++) {   // 12 and 13 are the last non-saturate dst factor and saturate (src only)
            PS ps = base(vs, fs); ps.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID;
            ps.blend.enable_blend = true; ps.blend.color_blend_op = SDL_GPU_BLENDOP_ADD; ps.blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            ps.blend.src_color_blendfactor = (SDL_GPUBlendFactor)s; ps.blend.dst_color_blendfactor = (SDL_GPUBlendFactor)d;
            ps.blend.src_alpha_blendfactor = (SDL_GPUBlendFactor)((s + 4) % 13 + 1); ps.blend.dst_alpha_blendfactor = (SDL_GPUBlendFactor)((d + 6) % 12 + 1);
            pl[s][d] = mkpipe(&ps); np++;
        }
    double tp = spk_ms() - t0;
    SDL_GPUBuffer *dummy = g_tri; (void)dummy;
    for (int s = 1; s <= 13; s++)
        for (int d = 1; d <= 12; d++) {
            bind_tri(&p, pl[s][d]);
            SDL_FColor cc = { (float)Cc[0], (float)Cc[1], (float)Cc[2], (float)Cc[3] };
            SDL_SetGPUBlendConstants(p.rp, cc);
            cell(&p, s - 1, d - 1, 1, 1, 0.5f, 1, 0, cs);
        }
    Uint8 *px = finish(&p);
    int bad = 0, tot = 0;
    for (int s = 1; s <= 13; s++)
        for (int d = 1; d <= 12; d++) {
            const Uint8 *q = px + ((d - 1) * 13 + (s - 1)) * 4;
            int sa = (s + 4) % 13 + 1, da = (d + 6) % 12 + 1;
            for (int ch = 0; ch < 4; ch++) {
                double sf = bf(ch == 3 ? sa : s, ch, Cs, Cd, Cc), df = bf(ch == 3 ? da : d, ch, Cs, Cd, Cc);
                double e = Cs[ch] * sf + Cd[ch] * df; e = e < 0 ? 0 : e > 1 ? 1 : e;
                tot++;
                if (!near8(q[ch], e)) { if (bad < 6) printf("    blend MISMATCH src %d dst %d (alpha %d/%d) ch %d: got %d want %.1f\n", s, d, sa, da, ch, q[ch], e * 255); bad++; }
            }
        }
    printf("  blend: %d src x 12 dst factors, colour and alpha factors differing per cell, constant colour set: %d of %d channel values match (tolerance 1.5/255); %d pipelines created in %.1f ms (%.2f ms each)\n",
           13, tot - bad, tot, np, tp, tp / np);
    free(px);
    // ops
    Pass p2 = begin(5, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0.6f, 0.3f, 0.9f, 0.5f }, false);
    SDL_GPUBlendOp ops[5] = { SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_REVERSE_SUBTRACT, SDL_GPU_BLENDOP_MIN, SDL_GPU_BLENDOP_MAX };
    for (int i = 0; i < 5; i++) {
        PS ps = base(vs, fs); ps.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; ps.blend.enable_blend = true;
        ps.blend.color_blend_op = ps.blend.alpha_blend_op = ops[i];
        ps.blend.src_color_blendfactor = ps.blend.src_alpha_blendfactor = ps.blend.dst_color_blendfactor = ps.blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        SDL_GPUGraphicsPipeline *q = mkpipe(&ps);
        bind_tri(&p2, q); cell(&p2, i, 0, 1, 1, 0.5f, 1, 0, cs);
    }
    px = finish(&p2);
    const char *on[5] = { "ADD", "SUBTRACT", "REVERSE_SUBTRACT", "MIN", "MAX" };
    for (int i = 0; i < 5; i++) {
        double e[3];
        for (int ch = 0; ch < 3; ch++) {
            double s = Cs[ch], d = Cd[ch];
            e[ch] = i == 0 ? s + d : i == 1 ? s - d : i == 2 ? d - s : i == 3 ? fmin(s, d) : fmax(s, d);
            e[ch] = e[ch] < 0 ? 0 : e[ch] > 1 ? 1 : e[ch];
        }
        printf("  blend op %-17s got %3d %3d %3d want %3.0f %3.0f %3.0f  %s\n", on[i], px[i * 4], px[i * 4 + 1], px[i * 4 + 2], e[0] * 255, e[1] * 255, e[2] * 255,
               near8(px[i * 4], e[0]) && near8(px[i * 4 + 1], e[1]) && near8(px[i * 4 + 2], e[2]) ? "ok" : "MISMATCH");
    }
    free(px);
}

// ---------------------------------------------------------------- T2 depth func / write
static void test_depth(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragSrc, 1);
    SDL_GPUCompareOp fn[8] = { SDL_GPU_COMPAREOP_NEVER, SDL_GPU_COMPAREOP_LESS, SDL_GPU_COMPAREOP_EQUAL, SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
                               SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_NOT_EQUAL, SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, SDL_GPU_COMPAREOP_ALWAYS };
    const char *nm[8] = { "NEVER", "LESS", "EQUAL", "LEQUAL", "GREATER", "NOTEQUAL", "GEQUAL", "ALWAYS" };
    float zs[3] = { 0.3f, 0.5f, 0.7f };
    Pass p = begin(8, 3, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, true);
    const float red[4] = { 1, 0, 0, 1 }, blue[4] = { 0, 0, 1, 1 };
    PS a = base(vs, fs); a.depth_test = true; a.depth_write = true; a.func = SDL_GPU_COMPAREOP_ALWAYS;
    SDL_GPUGraphicsPipeline *pa = mkpipe(&a);
    for (int z = 0; z < 3; z++)
        for (int f = 0; f < 8; f++) {
            PS b = base(vs, fs); b.depth_test = true; b.depth_write = true; b.func = fn[f];
            SDL_GPUGraphicsPipeline *pb = mkpipe(&b);
            bind_tri(&p, pa); cell(&p, f, z, 1, 1, 0.5f, 1, 0, red);
            bind_tri(&p, pb); cell(&p, f, z, 1, 1, zs[z], 1, 0, blue);
        }
    Uint8 *px = finish(&p);
    int bad = 0;
    printf("  depth func (B drawn over A=0.5): rows z_B=0.3/0.5/0.7, '#'=B passed\n");
    for (int z = 0; z < 3; z++) {
        printf("    z_B=%.1f:", zs[z]);
        for (int f = 0; f < 8; f++) {
            int pass = px[(z * 8 + f) * 4 + 2] > 128;
            double zb = zs[z], za = 0.5; int want = 0;
            switch (fn[f]) { case SDL_GPU_COMPAREOP_NEVER: want = 0; break; case SDL_GPU_COMPAREOP_LESS: want = zb < za; break; case SDL_GPU_COMPAREOP_EQUAL: want = zb == za; break;
            case SDL_GPU_COMPAREOP_LESS_OR_EQUAL: want = zb <= za; break; case SDL_GPU_COMPAREOP_GREATER: want = zb > za; break; case SDL_GPU_COMPAREOP_NOT_EQUAL: want = zb != za; break;
            case SDL_GPU_COMPAREOP_GREATER_OR_EQUAL: want = zb >= za; break; default: want = 1; }
            printf(" %s%s", nm[f], pass ? "#" : "."); if (pass != want) { bad++; printf("(WANT %d)", want); }
        }
        printf("\n");
    }
    printf("  depth func: %d mismatches of 24\n", bad);
    free(px);
    // write mask: B (no write, z 0.3) then C (z 0.4, LESS): C must still pass over A=0.5; and test-disabled + write requested must NOT write
    Pass q = begin(4, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, true);
    PS nw = base(vs, fs); nw.depth_test = true; nw.depth_write = false; nw.func = SDL_GPU_COMPAREOP_LESS;
    PS wr = base(vs, fs); wr.depth_test = true; wr.depth_write = true; wr.func = SDL_GPU_COMPAREOP_LESS;
    PS off = base(vs, fs); off.depth_test = false; off.depth_write = true; off.func = SDL_GPU_COMPAREOP_LESS;
    SDL_GPUGraphicsPipeline *pnw = mkpipe(&nw), *pwr = mkpipe(&wr), *poff = mkpipe(&off);
    const float green[4] = { 0, 1, 0, 1 };
    bind_tri(&q, pwr); cell(&q, 0, 0, 4, 1, 0.5f, 1, 0, red);         // A
    bind_tri(&q, pnw); cell(&q, 0, 0, 1, 1, 0.1f, 1, 0, blue);        // cell 0: B no-write at 0.1
    bind_tri(&q, pwr); cell(&q, 0, 0, 1, 1, 0.4f, 1, 0, green);       // C at 0.4 LESS: passes only if B did not write
    bind_tri(&q, poff); cell(&q, 1, 0, 1, 1, 0.1f, 1, 0, blue);       // cell 1: test OFF, write requested, z 0.1
    bind_tri(&q, pwr); cell(&q, 1, 0, 1, 1, 0.4f, 1, 0, green);       // C: passes only if the OFF draw did not write depth
    px = finish(&q);
    printf("  depth write mask: after a no-write draw at z=0.1, a LESS draw at 0.4 over 0.5 %s (want passes); after a test-DISABLED draw with write requested, it %s (GL: test off also means no write; want passes)\n",
           px[1] > 128 ? "passes" : "FAILS", px[5] > 128 ? "passes" : "FAILS");
    free(px);
}

// ---------------------------------------------------------------- T3 depth bias
static void test_bias(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragSrc, 1);
    const float cvals[6] = { 0, -1, -2, -4, 2, -8 };
    const float zs[3] = { 0.1f, 0.5f, 0.9f };
    const float red[4] = { 1, 0, 0, 1 }, blue[4] = { 0, 0, 1, 1 };
    const double ulp = 1.0 / 16777216.0;
    printf("  depth bias constant factor, D32F, B at z + m * 2^-24 drawn over A at z (LESS): the largest m that still passes\n");
    printf("    (GL polygon offset with a 24-bit buffer: B passes iff m + c < 0, so largest m = -c - 1)\n");
    for (int ci = 0; ci < 6; ci++) {
        printf("    c = %+3.0f: ", cvals[ci]);
        for (int zi = 0; zi < 3; zi++) {
            Pass p = begin(12, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, true);
            PS a = base(vs, fs); a.depth_test = a.depth_write = true; a.func = SDL_GPU_COMPAREOP_LESS;
            PS b = a; b.depth_write = false; b.bias_on = true; b.bias_c = cvals[ci];
            SDL_GPUGraphicsPipeline *pa = mkpipe(&a), *pb = mkpipe(&b);
            for (int m = 0; m < 12; m++) {
                bind_tri(&p, pa); cell(&p, m, 0, 1, 1, zs[zi], 1, 0, red);
                bind_tri(&p, pb); cell(&p, m, 0, 1, 1, (float)(zs[zi] + (double)(m - 4) * ulp), 1, 0, blue);   // m-4: from 4 ulps NEARER
            }
            Uint8 *px = finish(&p);
            int last = -99; for (int m = 0; m < 12; m++) if (px[m * 4 + 2] > 128) last = m - 4;
            printf(" z=%.1f: m<=%d ", zs[zi], last);
            free(px);
        }
        printf("\n");
    }
    // slope factor on a tilted plane (z = 0.5 + 0.2 * x over the cell), B == A geometry, LESS, no constant bias
    {
        Pass p = begin(16, 4, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, true);
        PS a = base(vs, fs); a.depth_test = a.depth_write = true; a.func = SDL_GPU_COMPAREOP_LESS;
        float sl[3] = { 0, -1, 1 };
        SDL_GPUGraphicsPipeline *pa = mkpipe(&a);
        SDL_GPUGraphicsPipeline *pbs[3];
        for (int i = 0; i < 3; i++) { PS b = a; b.depth_write = false; b.bias_on = true; b.bias_s = sl[i]; pbs[i] = mkpipe(&b); }
        for (int i = 0; i < 3; i++) {
            bind_tri(&p, pa); cell(&p, 0, i, 16, 1, 0.5f, 1, 0.2f, red);
            bind_tri(&p, pbs[i]); cell(&p, 0, i, 16, 1, 0.5f, 1, 0.2f, blue);
        }
        Uint8 *px = finish(&p);
        for (int i = 0; i < 3; i++) { int n = 0; for (int x = 0; x < 16; x++) if (px[(i * 16 + x) * 4 + 2] > 128) n++; printf("  slope factor %+.0f on a tilted plane, same geometry as A: B passes on %d of 16 pixels\n", sl[i], n); }
        free(px);
    }
    // the engine's decal offset: glPolygonOffset(-1, -2) = slope -1, constant -2, on the SAME plane
    {
        Pass p = begin(16, 2, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, true);
        PS a = base(vs, fs); a.depth_test = a.depth_write = true; a.func = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        PS b = a; b.depth_write = false; b.bias_on = true; b.bias_s = -1; b.bias_c = -2;
        PS c = a; c.depth_write = false;
        SDL_GPUGraphicsPipeline *pa = mkpipe(&a), *pb = mkpipe(&b), *pc = mkpipe(&c);
        // B is the decal: z + 3 ulp FARTHER than the surface A; with (-1,-2) offset it must still win, without it it must lose
        for (int row = 0; row < 2; row++) {
            bind_tri(&p, pa); cell(&p, 0, row, 16, 1, 0.5f, 1, 0.1f, red);
            bind_tri(&p, row ? pb : pc); cell(&p, 0, row, 16, 1, 0.5f + 3.0f / 16777216.0f, 1, 0.1f, blue);
        }
        Uint8 *px = finish(&p);
        int n0 = 0, n1 = 0; for (int x = 0; x < 16; x++) { n0 += px[x * 4 + 2] > 128; n1 += px[(16 + x) * 4 + 2] > 128; }
        printf("  decal (B 3 ulp behind a tilted A, LEQUAL): no offset -> B wins %d/16 px; GL-style offset (slope -1, const -2) -> B wins %d/16 px\n", n0, n1);
        free(px);
    }
}

// ---------------------------------------------------------------- T4 cull / T5 orientation / T6 scissor
static void test_cull(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragSrc, 1);
    SDL_GPUCullMode cm[3] = { SDL_GPU_CULLMODE_NONE, SDL_GPU_CULLMODE_FRONT, SDL_GPU_CULLMODE_BACK };
    const char *cn[3] = { "NONE", "FRONT", "BACK" };
    SDL_GPUFrontFace ff[2] = { SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE, SDL_GPU_FRONTFACE_CLOCKWISE };
    const float white[4] = { 1, 1, 1, 1 };
    Pass p = begin(12, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
    int idx = 0;
    for (int c = 0; c < 3; c++) for (int f = 0; f < 2; f++) for (int w = 0; w < 2; w++) {
        PS s = base(vs, fs); s.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; s.cull = cm[c]; s.front = ff[f];
        SDL_GPUGraphicsPipeline *pl = mkpipe(&s);
        bind_tri(&p, pl); cell(&p, idx++, 0, 1, 1, 0.5f, w ? -1.0f : 1.0f, 0, white);   // mirror = -1: the triangle is clockwise in NDC
    }
    Uint8 *px = finish(&p);
    idx = 0; int bad = 0;
    printf("  cull (triangle winding as seen in NDC with +y up, i.e. the GL convention):\n");
    for (int c = 0; c < 3; c++) for (int f = 0; f < 2; f++) for (int w = 0; w < 2; w++) {
        int ccw = !w, front = (ff[f] == SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE) == ccw;
        int want = cm[c] == SDL_GPU_CULLMODE_NONE || (cm[c] == SDL_GPU_CULLMODE_BACK && front) || (cm[c] == SDL_GPU_CULLMODE_FRONT && !front);
        int got = px[idx * 4] > 128;
        if (got != want) bad++;
        idx++;
    }
    printf("    cull %s/%s/%s x front CCW/CW x winding CCW/CW: %d mismatches of 12 against the GL rule (CCW front + CULL_BACK keeps CCW)\n", cn[0], cn[1], cn[2], bad);
    free(px);
}

static void test_orient(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragSrc, 1), ft = mk(kFragTex, 1);
    // geometry: the NDC upper half (y > 0) -> which readback row?
    Pass p = begin(4, 4, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
    PS s = base(vs, fs); s.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; SDL_GPUGraphicsPipeline *pl = mkpipe(&s);
    bind_tri(&p, pl);
    const float white[4] = { 1, 1, 1, 1 };
    SDL_GPUViewport vp = { 0, 0, 4, 2, 0, 1 }; SDL_SetGPUViewport(p.rp, &vp);   // viewport y = 0, height 2: the TOP half in SDL_GPU?
    float vz[4] = { 0.5f, 1, 0, 0 }; SDL_PushGPUVertexUniformData(p.cb, 0, vz, 16); SDL_PushGPUFragmentUniformData(p.cb, 0, white, 16);
    SDL_DrawGPUPrimitives(p.rp, 3, 1, 0, 0);
    Uint8 *px = finish(&p);
    printf("  viewport (0,0,4,2) on a 4x4 target: readback row 0 %s, row 3 %s  => viewport y=0 is the %s of the image (framebuffer origin top-left, like Metal/D3D, NOT GL's bottom-left)\n",
           px[0] ? "covered" : "empty", px[12 * 4] ? "covered" : "empty", px[0] ? "TOP" : "BOTTOM");
    free(px);
    // NDC +y: a triangle only in the upper NDC half; draw via a mirrored y? use the full triangle with scissor-less viewport covering all, sample the uv varying: v_uv.y = ndc.y*0.5+0.5
    // texture: 1x2, row 0 red, row 1 blue; sample at v = 0.25 via a uniform
    Uint8 tx[2 * 4] = { 255, 0, 0, 255,  0, 0, 255, 255 };
    SDL_GPUTexture *t = mktex2d(1, 2, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, tx, 4);
    SDL_GPUSamplerCreateInfo sc = {0}; sc.min_filter = sc.mag_filter = SDL_GPU_FILTER_NEAREST; sc.address_mode_u = sc.address_mode_v = sc.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    SDL_GPUSampler *sm = SDL_CreateGPUSampler(D, &sc);
    Pass q = begin(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
    PS s2 = base(vs, ft); s2.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; SDL_GPUGraphicsPipeline *p2 = mkpipe(&s2);
    bind_tri(&q, p2);
    SDL_GPUTextureSamplerBinding tb = { t, sm }; SDL_BindGPUFragmentSamplers(q.rp, 0, &tb, 1);
    float uv[4] = { 0.5f, 0.25f, 0, 0 }; SDL_PushGPUVertexUniformData(q.cb, 0, vz, 16); SDL_PushGPUFragmentUniformData(q.cb, 0, uv, 16);
    SDL_DrawGPUPrimitives(q.rp, 3, 1, 0, 0);
    px = finish(&q);
    printf("  texture upload orientation: a 1x2 texture whose first uploaded row is red, sampled at v=0.25: got %s => v=0 is the FIRST uploaded row (top-left origin; GL's v=0 is the same first row, so GL-style uploads and uv need no flip, but render-target readback/blit orientation differs)\n",
           px[0] > 128 ? "red (first row)" : "blue (last row)");
    free(px);
}

static void test_scissor(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragSrc, 1);
    Pass p = begin(8, 8, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
    PS s = base(vs, fs); s.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; SDL_GPUGraphicsPipeline *pl = mkpipe(&s);
    bind_tri(&p, pl);
    const float white[4] = { 1, 1, 1, 1 };
    SDL_GPUViewport vp = { 0, 0, 8, 8, 0, 1 }; SDL_SetGPUViewport(p.rp, &vp);
    SDL_Rect sc = { 2, 3, 4, 2 }; SDL_SetGPUScissor(p.rp, &sc);
    float vz[4] = { 0.5f, 1, 0, 0 }; SDL_PushGPUVertexUniformData(p.cb, 0, vz, 16); SDL_PushGPUFragmentUniformData(p.cb, 0, white, 16);
    SDL_DrawGPUPrimitives(p.rp, 3, 1, 0, 0);
    Uint8 *px = finish(&p);
    int n = 0, inside = 0; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (px[(y * 8 + x) * 4]) { n++; if (x >= 2 && x < 6 && y >= 3 && y < 5) inside++; }
    printf("  scissor SDL_SetGPUScissor (2,3,4,2) in top-left-origin pixels: %d pixels drawn, %d of them inside the rect (want 8 / 8)\n", n, inside);
    free(px);
}

// ---------------------------------------------------------------- T7 samplers
static double wrapi(double i, int n, int mode)   // texel index i (integer) -> texel after wrap
{
    if (mode == 0) { int k = (int)i % n; return k < 0 ? k + n : k; }
    if (mode == 1) return i < 0 ? 0 : i > n - 1 ? n - 1 : i;
    int period = 2 * n, k = (int)i % period; if (k < 0) k += period; return k < n ? k : period - 1 - k;
}
static void expect_sample(double u, int mode, int linear, double out[2])   // 2-texel texture: texel0 red, texel1 green
{
    const int n = 2; double tex[2][2] = { { 1, 0 }, { 0, 1 } };
    if (!linear) { int i = (int)wrapi(floor(u * n), n, mode); out[0] = tex[i][0]; out[1] = tex[i][1]; return; }
    double x = u * n - 0.5, f = x - floor(x); int i0 = (int)floor(x);
    int a = (int)wrapi(i0, n, mode), b = (int)wrapi(i0 + 1, n, mode);
    out[0] = tex[a][0] * (1 - f) + tex[b][0] * f; out[1] = tex[a][1] * (1 - f) + tex[b][1] * f;
}

static void test_sampler(void)
{
    Sh vs = mk(kVertSrc, 0), ft = mk(kFragTex, 1);
    Uint8 tx[8] = { 255, 0, 0, 255,  0, 255, 0, 255 };
    SDL_GPUTexture *t = mktex2d(2, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, tx, 4);
    SDL_GPUSamplerAddressMode am[3] = { SDL_GPU_SAMPLERADDRESSMODE_REPEAT, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT };
    const char *an[3] = { "REPEAT", "CLAMP_TO_EDGE", "MIRRORED_REPEAT" };
    const float us[6] = { 1.25f, -0.25f, 0.5f, 1.0f, 0.0f, 2.6f };
    Pass p = begin(6, 6, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
    PS s = base(vs, ft); s.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; SDL_GPUGraphicsPipeline *pl = mkpipe(&s);
    bind_tri(&p, pl);
    SDL_GPUSampler *smp[6];
    double t0 = spk_ms();
    for (int w = 0; w < 3; w++) for (int l = 0; l < 2; l++) {
        SDL_GPUSamplerCreateInfo sc = {0}; sc.min_filter = sc.mag_filter = l ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        sc.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST; sc.address_mode_u = sc.address_mode_v = sc.address_mode_w = am[w];
        smp[w * 2 + l] = SDL_CreateGPUSampler(D, &sc);
    }
    double tsamp = (spk_ms() - t0) / 6;
    for (int k = 0; k < 6; k++)
        for (int u = 0; u < 6; u++) {
            SDL_GPUTextureSamplerBinding tb = { t, smp[k] }; SDL_BindGPUFragmentSamplers(p.rp, 0, &tb, 1);
            float uv[4] = { us[u], 0.5f, 0, 0 }; SDL_GPUViewport vp = { (float)u, (float)k, 1, 1, 0, 1 }; SDL_SetGPUViewport(p.rp, &vp);
            float vz[4] = { 0.5f, 1, 0, 0 }; SDL_PushGPUVertexUniformData(p.cb, 0, vz, 16); SDL_PushGPUFragmentUniformData(p.cb, 0, uv, 16);
            SDL_DrawGPUPrimitives(p.rp, 3, 1, 0, 0);
        }
    Uint8 *px = finish(&p);
    int bad = 0;
    for (int k = 0; k < 6; k++) for (int u = 0; u < 6; u++) {
        double e[2]; expect_sample(us[u], k / 2, k & 1, e);
        const Uint8 *q = px + (k * 6 + u) * 4;
        if (!near8(q[0], e[0]) || !near8(q[1], e[1])) { bad++; printf("    sampler MISMATCH %s %s u=%.2f: got %d %d want %.0f %.0f\n", an[k / 2], k & 1 ? "LINEAR" : "NEAREST", us[u], q[0], q[1], e[0] * 255, e[1] * 255); }
    }
    printf("  sampler wrap x filter (separate SDL_GPUSampler objects bound per draw with the texture): %d mismatches of 36; creating a sampler costs %.3f ms\n", bad, tsamp);
    free(px);
}

// ---------------------------------------------------------------- T8 uniform layout / sizes
static void test_uniform(void)
{
    Sh vs = mk(kVertSrc, 0), fs = mk(kFragStd, 1);
    Pass p = begin(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
    PS s = base(vs, fs); s.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; SDL_GPUGraphicsPipeline *pl = mkpipe(&s);
    bind_tri(&p, pl);
    // std140: vec3 a[2] stride 16 (32 B) | ivec4 b[3] (48 B) at 32 | mat4 m (64 B) at 80 | int n at 144 | float f[3] stride 16 at 160 (48 B) = 208 B
    unsigned char blk[256]; memset(blk, 0, sizeof blk);
    float *fa = (float *)blk; int *ia = (int *)blk;
    fa[4 + 1] = 0.25f;                 // a[1].y
    ia[8 + 2 * 4 + 2] = 40;            // b[2].z
    fa[20 + 1 * 4 + 2] = 0.5f;         // m[1][2] (column 1, row 2)
    ia[36] = 3;                        // n
    fa[40 + 2 * 4] = 0.1f;             // f[2]
    SDL_GPUViewport vp = { 0, 0, 1, 1, 0, 1 }; SDL_SetGPUViewport(p.rp, &vp);
    float vz[4] = { 0.5f, 1, 0, 0 }; SDL_PushGPUVertexUniformData(p.cb, 0, vz, 16); SDL_PushGPUFragmentUniformData(p.cb, 0, blk, 208);
    SDL_DrawGPUPrimitives(p.rp, 3, 1, 0, 0);
    Uint8 *px = finish(&p);
    printf("  std140 probe (vec3[2], ivec4[3], mat4, int, float[3]; 208 B pushed): got %d %d %d %d want %.0f %.0f %.0f %.0f  %s\n", px[0], px[1], px[2], px[3], 0.55 * 255, 0.4 * 255, 0.5 * 255, 0.1 * 255,
           near8(px[0], 0.55) && near8(px[1], 0.40) && near8(px[2], 0.5) && near8(px[3], 0.1) ? "ok" : "MISMATCH");
    free(px);
    // push sizes and throughput
    {
        Pass q = begin(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
        bind_tri(&q, pl);
        static unsigned char big[70000];
        double t0 = spk_ms();
        for (int i = 0; i < 4000; i++) { SDL_PushGPUFragmentUniformData(q.cb, 0, big, 1536); SDL_PushGPUVertexUniformData(q.cb, 0, vz, 16); SDL_DrawGPUPrimitives(q.rp, 3, 1, 0, 0); }
        double t1 = spk_ms();
        Uint8 *px2 = finish(&q); free(px2);
        printf("  4000 draws each pushing a 1536 B fragment block + 16 B vertex block: encode %.2f ms (%.2f us per draw), submit+wait %.2f ms\n", t1 - t0, (t1 - t0) * 1000 / 4000, spk_ms() - t1);
        for (int sz = 16384; sz <= 32768; sz *= 2)  /* 65536 was tried: it overruns SDL_gpu_metal.m's 32768 B uniform pool slot and SEGFAULTS in memmove (no size check in 3.4.10) */ {
            Pass r = begin(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 1 }, false);
            bind_tri(&r, pl);
            SDL_ClearError();
            SDL_PushGPUFragmentUniformData(r.cb, 0, big, (Uint32)sz); SDL_DrawGPUPrimitives(r.rp, 3, 1, 0, 0);
            const char *e = SDL_GetError();
            Uint8 *px3 = finish(&r); free(px3);
            printf("  one %5d B push: %s\n", sz, e && *e ? e : "accepted");
        }
    }
}

// ---------------------------------------------------------------- T9 vertex formats and index buffers
static void test_vertex(void)
{
    Sh vs = mk(kVertFmt, 0), fs = mk(kFragVary, 1);
    struct V { float p[3]; Uint8 c[4]; Uint16 bone[2]; Sint8 n[4]; } v[4];
    float xy[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int i = 0; i < 4; i++) { v[i].p[0] = xy[i][0]; v[i].p[1] = xy[i][1]; v[i].p[2] = 0.5f; v[i].c[0] = 255; v[i].c[1] = 128; v[i].c[2] = 0; v[i].c[3] = 255; v[i].bone[0] = 7; v[i].bone[1] = 0; v[i].n[0] = -127; v[i].n[1] = 64; v[i].n[2] = 0; v[i].n[3] = 0; }
    SDL_GPUBuffer *vb = mkbuf(SDL_GPU_BUFFERUSAGE_VERTEX, v, sizeof v);
    Uint16 i16[6] = { 0, 1, 2, 0, 2, 3 }; Uint32 i32[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_GPUBuffer *ib16 = mkbuf(SDL_GPU_BUFFERUSAGE_INDEX, i16, sizeof i16), *ib32 = mkbuf(SDL_GPU_BUFFERUSAGE_INDEX, i32, sizeof i32);
    for (int w = 0; w < 2; w++) {
        Pass p = begin(4, 4, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 0 }, false);
        PS s = base(vs, fs); s.dfmt = SDL_GPU_TEXTUREFORMAT_INVALID; s.layout = 1; SDL_GPUGraphicsPipeline *pl = mkpipe(&s);
        SDL_BindGPUGraphicsPipeline(p.rp, pl);
        SDL_GPUBufferBinding bb = { vb, 0 }; SDL_BindGPUVertexBuffers(p.rp, 0, &bb, 1);
        SDL_GPUBufferBinding ib = { w ? ib32 : ib16, 0 };
        SDL_BindGPUIndexBuffer(p.rp, &ib, w ? SDL_GPU_INDEXELEMENTSIZE_32BIT : SDL_GPU_INDEXELEMENTSIZE_16BIT);
        SDL_DrawGPUIndexedPrimitives(p.rp, 6, 1, 0, 0, 0);
        Uint8 *px = finish(&p);
        int cov = 0; for (int i = 0; i < 16; i++) cov += px[i * 4 + 3] != 0;
        printf("  indexed draw, %s indices: %d of 16 pixels covered; vertex formats (UBYTE4_NORM colour, USHORT2 -> float bone 7, BYTE4 normal 64): pixel = %d %d %d %d, want %.0f %.0f %.0f %.0f  %s\n", w ? "32-bit" : "16-bit", cov,
               px[0], px[1], px[2], px[3], 255.0, 0.7 * 255, 64.0 / 127 * 255, 128.0 / 255 * 255, near8(px[0], 1) && near8(px[1], 0.7) && near8(px[2], 64.0 / 127) && near8(px[3], 128.0 / 255) ? "ok" : "MISMATCH");
        free(px);
    }
}

// ---------------------------------------------------------------- T10 vertex-stage storage buffer and texture fetch
static void test_storage(void)
{
    Sh vs = mk(kVertStore, 0), fs = mk(kFragVary, 1);
    printf("  vertex shader resources reflected: samplers %u storage buffers %u uniform buffers %u\n", vs.ri.num_samplers, vs.ri.num_storage_buffers, vs.ri.num_uniform_buffers);
    float d[4][4] = { {0,0,0,0}, {0.25f,0,0,0}, {0,0,0,0.5f}, {0,0,0,0} };
    SDL_GPUBuffer *sb = mkbuf(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, d, sizeof d);
    float pal[2][4] = { {0.9f,0,0,1}, {0,0.6f,0,1} };
    SDL_GPUTextureCreateInfo tci = {0}; tci.type = SDL_GPU_TEXTURETYPE_2D; tci.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT; tci.width = 2; tci.height = 1;
    tci.layer_count_or_depth = 1; tci.num_levels = 1; tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(D, &tci);
    SDL_GPUTransferBufferCreateInfo tbi = { SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, sizeof pal, 0 };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(D, &tbi);
    void *m = SDL_MapGPUTransferBuffer(D, tb, false); memcpy(m, pal, sizeof pal); SDL_UnmapGPUTransferBuffer(D, tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(D); SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureTransferInfo ti = { tb, 0, 2, 1 }; SDL_GPUTextureRegion r = {0}; r.texture = t; r.w = 2; r.h = 1; r.d = 1;
    SDL_UploadToGPUTexture(cp, &ti, &r, false); SDL_EndGPUCopyPass(cp); SDL_SubmitGPUCommandBuffer(cb);
    SDL_GPUSamplerCreateInfo sc = {0}; sc.min_filter = sc.mag_filter = SDL_GPU_FILTER_NEAREST; SDL_GPUSampler *sm = SDL_CreateGPUSampler(D, &sc);
    Pass p = begin(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, (SDL_FColor){ 0, 0, 0, 0 }, false);
    SDL_GPUVertexBufferDescription none = {0}; (void)none;
    SDL_GPUColorTargetDescription ctd = {0}; ctd.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo pi = {0}; pi.vertex_shader = vs.s; pi.fragment_shader = fs.s; pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE; pi.target_info.color_target_descriptions = &ctd; pi.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline *pl = SDL_CreateGPUGraphicsPipeline(D, &pi);
    SDL_BindGPUGraphicsPipeline(p.rp, pl);
    SDL_GPUTextureSamplerBinding tsb = { t, sm }; SDL_BindGPUVertexSamplers(p.rp, 0, &tsb, 1);
    SDL_GPUBuffer *sbs[1] = { sb }; SDL_BindGPUVertexStorageBuffers(p.rp, 0, sbs, 1);
    SDL_DrawGPUPrimitives(p.rp, 3, 1, 0, 0);
    Uint8 *px = finish(&p);
    printf("  vertex storage buffer + vertex texelFetch(RGBA32F, nearest): pixel = %d %d %d %d, want %.0f %.0f %.0f %.0f  %s\n", px[0], px[1], px[2], px[3], 0.25 * 255, 0.6 * 255, 0.5 * 255, 0.9 * 255,
           near8(px[0], 0.25) && near8(px[1], 0.6) && near8(px[2], 0.5) && near8(px[3], 0.9) ? "ok" : "MISMATCH");
    free(px);
}

// ---------------------------------------------------------------- T11 formats and limits
static void test_formats(void)
{
    struct { const char *n; SDL_GPUTextureFormat f; SDL_GPUTextureType t; SDL_GPUTextureUsageFlags u; } c[] = {
        { "R8_UNORM sampler", SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "R8_UNORM color target", SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET },
        { "RGBA8 2D_ARRAY sampler", SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "BC3 (DXT5) sampler", SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "BC3 2D_ARRAY sampler", SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D_ARRAY, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "BC7 sampler", SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "3D RGBA8 sampler", SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_3D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "RGBA32F sampler", SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "RGBA32F color target", SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET },
        { "RGBA16F color target", SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET },
        { "RG16F color target", SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET },
        { "RGB8 (no such format)", SDL_GPU_TEXTUREFORMAT_INVALID, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
        { "ASTC 4x4", SDL_GPU_TEXTUREFORMAT_ASTC_4x4_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER },
    };
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        if (c[i].f == SDL_GPU_TEXTUREFORMAT_INVALID) { printf("  format %-26s no SDL_GPU equivalent (expand to RGBA8 on upload)\n", c[i].n); continue; }
        printf("  format %-26s %s\n", c[i].n, SDL_GPUTextureSupportsFormat(D, c[i].f, c[i].t, c[i].u) ? "supported" : "NOT supported");
    }
    printf("  sample counts for RGBA8: 1 %s, 2 %s, 4 %s, 8 %s\n", SDL_GPUTextureSupportsSampleCount(D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_SAMPLECOUNT_1) ? "y" : "n",
           SDL_GPUTextureSupportsSampleCount(D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_SAMPLECOUNT_2) ? "y" : "n", SDL_GPUTextureSupportsSampleCount(D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_SAMPLECOUNT_4) ? "y" : "n",
           SDL_GPUTextureSupportsSampleCount(D, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_SAMPLECOUNT_8) ? "y" : "n");
}

int main(int argc, char **argv)
{
    D = spk_device();
    if (!D) return 1;
    if (!SDL_ShaderCross_Init()) return 1;
    float tri[9] = { -1, -1, 0,  3, -1, 0,  -1, 3, 0 };
    g_tri = mkbuf(SDL_GPU_BUFFERUSAGE_VERTEX, tri, sizeof tri);
    const char *want = argc > 1 ? argv[1] : "all";
#define T(n, f) if (!strcmp(want, "all") || !strcmp(want, n)) { printf("== %s\n", n); f(); }
    T("blend", test_blend) T("depth", test_depth) T("bias", test_bias) T("cull", test_cull) T("orient", test_orient) T("scissor", test_scissor)
    T("sampler", test_sampler) T("uniform", test_uniform) T("vertex", test_vertex) T("storage", test_storage) T("formats", test_formats)
    SDL_DestroyGPUDevice(D);
    return 0;
}
