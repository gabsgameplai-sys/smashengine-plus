// Q2/Q3/Q5: the shader chain. GLSL (Vulkan dialect) -> SPIR-V (glslang C API, in process) -> MSL (SDL_ShaderCross, spirv-cross)
// -> SDL_GPUShader (Metal newLibraryWithSource) -> SDL_GPUGraphicsPipeline, each step timed, for a trivial textured
// quad and for the engine's real generated TEV programs; plus an on-disk MSL cache (second launch skips the first
// steps) and the HLSL alternative (HLSL -> SPIR-V through DXC -> MSL).
//
//   chain <dumpdir> <cachedir>        dumpdir: kGLSL.glsl + fs_NN.glsl (dumped by the TEMPORARY SM_DUMP_FS patch)
//   env SPK_NONCE=n   prepend "// nonce n" to the MSL so Metal's own on-disk shader cache cannot hit (cold driver)
//   env SPK_OPT=1     run glslang's spirv-opt pass in the SPIR-V step
//   env SPK_ONLY=name run only the pair with that name
//   env SPK_HLSL=1    also time the HLSL route for each stage (SPIR-V -> HLSL -> DXC -> SPIR-V)
#include "common.h"
#include <sys/stat.h>
#include <dirent.h>

static const char *kTrivVert =
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec2 a_uv;\n"
    "layout(location = 0) out vec2 v_uv;\n"
    "void main() { v_uv = a_uv; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
static const char *kTrivFrag =
    "layout(set = 2, binding = 0) uniform sampler2D u_tex;\n"
    "layout(std140, set = 3, binding = 0) uniform P { vec4 u_tint; };\n"
    "layout(location = 0) in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_col;\n"
    "void main() { o_col = texture(u_tex, v_uv) * u_tint; }\n";

typedef struct {
    char *msl; size_t msl_len; SDL_ShaderCross_GraphicsShaderResourceInfo ri;
    SpkGlTimes gl; size_t spv_bytes; double t_reflect, t_msl, t_load; int cached;
    unsigned *spv; size_t nwords;
} Stage;

// SPK_CULL=1: SDL_SHADERCROSS_PROP_SHADER_CULL_UNUSED_BINDINGS_BOOLEAN on reflect and transpile
static SDL_PropertiesID cull_props(void) { if (!getenv("SPK_CULL")) return 0; SDL_PropertiesID p = SDL_CreateProperties(); SDL_SetBooleanProperty(p, SDL_SHADERCROSS_PROP_SHADER_CULL_UNUSED_BINDINGS_BOOLEAN, true); return p; }
static int file_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

static Stage get_stage(const char *name, const char *src, int frag, int convert, const char *cachedir)
{
    Stage s; memset(&s, 0, sizeof s);
    char fm[512], fi[512];
    snprintf(fm, sizeof fm, "%s/%s.%s.msl", cachedir, name, frag ? "frag" : "vert");
    snprintf(fi, sizeof fi, "%s/%s.%s.meta", cachedir, name, frag ? "frag" : "vert");
    if (file_exists(fm) && file_exists(fi)) {
        double t0 = spk_ms();
        s.msl = spk_read(fm, &s.msl_len);
        char *m = spk_read(fi, NULL);
        unsigned a, b, c, d;
        sscanf(m, "%u %u %u %u", &a, &b, &c, &d);
        s.ri.num_samplers = a; s.ri.num_storage_textures = b; s.ri.num_storage_buffers = c; s.ri.num_uniform_buffers = d;
        free(m);
        s.t_load = spk_ms() - t0; s.cached = 1;
        return s;
    }
    int opt = getenv("SPK_OPT") ? atoi(getenv("SPK_OPT")) : 0;
    s.spv = spk_glsl_to_spv(src, frag, convert, opt, &s.gl, &s.nwords, NULL, NULL);
    if (!s.spv) { fprintf(stderr, "stage %s failed\n", name); exit(1); }
    s.spv_bytes = s.nwords * 4;
    double t0 = spk_ms();
    SDL_ShaderCross_GraphicsShaderMetadata *md = SDL_ShaderCross_ReflectGraphicsSPIRV((const Uint8 *)s.spv, s.spv_bytes, cull_props());
    s.t_reflect = spk_ms() - t0;
    if (!md) { fprintf(stderr, "reflect: %s\n", SDL_GetError()); exit(1); }
    s.ri = md->resource_info;
    SDL_free(md);
    char *msl = spk_spv_to_msl(s.spv, s.nwords, frag, getenv("SPK_MSLVER"), &s.t_msl);
    if (!msl) exit(1);
    s.msl = msl; s.msl_len = strlen(msl);
    spk_write(fm, msl, s.msl_len);
    char meta[128]; snprintf(meta, sizeof meta, "%u %u %u %u\n", s.ri.num_samplers, s.ri.num_storage_textures, s.ri.num_storage_buffers, s.ri.num_uniform_buffers);
    spk_write(fi, meta, strlen(meta));
    char fs[512]; snprintf(fs, sizeof fs, "%s/%s.%s.spv", cachedir, name, frag ? "frag" : "vert");
    spk_write(fs, s.spv, s.spv_bytes);
    return s;
}

// Makes an MSL text unique to Metal's on-disk caches. A comment changes only the source hash (the AIR -> GPU binary
// step then still hits its own cache), so the first float literal of the function body is also perturbed: the AIR differs.
static char *perturb(const char *msl, const char *tag)
{
    size_t l = strlen(msl) + 256; char *o = malloc(l);
    int h = 0; for (const char *c = tag; *c; c++) h = h * 31 + *c;
    // an added term on the output: `out.<member>.x += <unique> * 1e-6;` before the LAST `return out;` (live code in any
    // shader; a literal changed at random can land in dead code and leave Metal's AIR, hence its caches, unchanged)
    const char *so = strstr(msl, "struct main0_out");
    const char *mark = so ? strstr(so, "[[color(0)]]") : NULL;
    if (!mark && so) mark = strstr(so, "[[position]]");
    const char *ret = NULL; for (const char *r = strstr(msl, "return out;"); r; r = strstr(r + 1, "return out;")) ret = r;
    if (!mark || !ret) { snprintf(o, l, "// %s\n%s", tag, msl); return o; }
    const char *e = mark; while (e > msl && e[-1] == ' ') e--;
    const char *bn = e; while (bn > msl && (bn[-1] == '_' || (bn[-1] >= 'a' && bn[-1] <= 'z') || (bn[-1] >= 'A' && bn[-1] <= 'Z') || (bn[-1] >= '0' && bn[-1] <= '9'))) bn--;
    char name[64]; snprintf(name, sizeof name, "%.*s", (int)(e - bn), bn);
    size_t head = (size_t)(ret - msl);
    int n = snprintf(o, l, "// %s\n", tag);
    memcpy(o + n, msl, head); n += (int)head;
    n += snprintf(o + n, l - (size_t)n, "out.%s.x += %d.0 * 1e-6; ", name, (h & 0x7fffffff) % 9973 + 1);
    strcpy(o + n, ret);
    return o;
}

static char *with_nonce(const char *msl)
{
    const char *n = getenv("SPK_NONCE");
    if (!n) return strdup(msl);
    return perturb(msl, n);
}

static int g_state_variant;   // 1: a different blend / depth func / cull / bias state on the same shaders
static SDL_GPUGraphicsPipeline *make_pipeline(SDL_GPUDevice *d, SDL_GPUShader *vs, SDL_GPUShader *fs, int mesh, double *t_ms)
{
    SDL_GPUVertexBufferDescription vb = {0};
    SDL_GPUVertexAttribute at[8]; memset(at, 0, sizeof at);
    int na = 0;
    if (!mesh) {
        vb.pitch = 16; at[na++] = (SDL_GPUVertexAttribute){ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0 };
        at[na++] = (SDL_GPUVertexAttribute){ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 8 };
    } else {   // RmVertex: pos f3, uv0 f2, uv1 f2, color u8x4n, bone u16 (+pad), nrm i8x4, uv2 f4
        vb.pitch = 56;
        at[na++] = (SDL_GPUVertexAttribute){ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0 };
        at[na++] = (SDL_GPUVertexAttribute){ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 12 };
        at[na++] = (SDL_GPUVertexAttribute){ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 20 };
        at[na++] = (SDL_GPUVertexAttribute){ 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 28 };
        at[na++] = (SDL_GPUVertexAttribute){ 4, 0, SDL_GPU_VERTEXELEMENTFORMAT_USHORT2, 32 };
        at[na++] = (SDL_GPUVertexAttribute){ 5, 0, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4, 36 };
        at[na++] = (SDL_GPUVertexAttribute){ 6, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 40 };
    }
    vb.slot = 0; vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUColorTargetDescription ctd = {0};
    ctd.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ctd.blend_state.enable_blend = true;
    ctd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA; ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ctd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE; ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    SDL_GPUGraphicsPipelineCreateInfo pi = {0};
    pi.vertex_shader = vs; pi.fragment_shader = fs;
    pi.vertex_input_state.vertex_buffer_descriptions = &vb; pi.vertex_input_state.num_vertex_buffers = 1;
    pi.vertex_input_state.vertex_attributes = at; pi.vertex_input_state.num_vertex_attributes = (Uint32)na;
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL; pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
    pi.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    pi.depth_stencil_state.enable_depth_test = true; pi.depth_stencil_state.enable_depth_write = true;
    pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    pi.target_info.color_target_descriptions = &ctd; pi.target_info.num_color_targets = 1;
    pi.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT; pi.target_info.has_depth_stencil_target = true;
    if (g_state_variant) {
        ctd.blend_state.enable_blend = false; pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE; pi.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
        pi.rasterizer_state.enable_depth_bias = true; pi.rasterizer_state.depth_bias_constant_factor = -2; pi.rasterizer_state.depth_bias_slope_factor = -1;
    }
    double t0 = spk_ms();
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(d, &pi);
    if (t_ms) *t_ms = spk_ms() - t0;
    if (!p) fprintf(stderr, "pipeline: %s\n", SDL_GetError());
    return p;
}

static void hlsl_route(const Stage *s, int frag, const char *tag)
{
    if (!s->spv) return;
    SDL_ShaderCross_SPIRV_Info si = {0};
    si.bytecode = (const Uint8 *)s->spv; si.bytecode_size = s->spv_bytes; si.entrypoint = "main";
    si.shader_stage = frag ? SDL_SHADERCROSS_SHADERSTAGE_FRAGMENT : SDL_SHADERCROSS_SHADERSTAGE_VERTEX;
    double t0 = spk_ms();
    char *hlsl = SDL_ShaderCross_TranspileHLSLFromSPIRV(&si);
    double t1 = spk_ms();
    if (!hlsl) { printf("  [hlsl %s] spirv->hlsl failed: %s\n", tag, SDL_GetError()); return; }
    SDL_ShaderCross_HLSL_Info hi = {0};
    hi.source = hlsl; hi.entrypoint = "main"; hi.shader_stage = si.shader_stage;
    size_t sz = 0;
    void *spv2 = SDL_ShaderCross_CompileSPIRVFromHLSL(&hi, &sz);
    double t2 = spk_ms();
    printf("  [hlsl %s] SPIR-V->HLSL %.2f ms (%zu B), HLSL->SPIR-V via DXC %.2f ms (%s, %zu B)\n", tag, t1 - t0, strlen(hlsl), t2 - t1,
           spv2 ? "ok" : SDL_GetError(), sz);
    if (spv2) {
        double t3 = spk_ms();
        SDL_ShaderCross_ShaderStage st = si.shader_stage;
        (void)st;
        char *msl = spk_spv_to_msl(spv2, sz / 4, frag, NULL, NULL);
        printf("      then SPIR-V->MSL %.2f ms\n", spk_ms() - t3);
        SDL_free(msl); SDL_free(spv2);
    }
    SDL_free(hlsl);
}

static void run_pair(SDL_GPUDevice *d, const char *name, const char *vsrc, const char *fsrc, int convert, int mesh, const char *cachedir)
{
    const char *only = getenv("SPK_ONLY");
    if (only && strcmp(only, name)) return;
    printf("== %s\n", name);
    Stage st[2];
    SDL_GPUShader *sh[2];
    for (int f = 0; f < 2; f++) {
        st[f] = get_stage(name, f ? fsrc : vsrc, f, convert, cachedir);
        Stage *s = &st[f];
        char *msl = with_nonce(s->msl);
        double tsh;
        sh[f] = spk_msl_shader(d, msl, f, &s->ri, &tsh);
        free(msl);
        if (s->cached)
            printf("  %-4s CACHED msl %zu B (read %.2f ms) | samplers %u ubo %u | SDL_CreateGPUShader (Metal newLibraryWithSource) %.2f ms\n",
                   f ? "frag" : "vert", s->msl_len, s->t_load, s->ri.num_samplers, s->ri.num_uniform_buffers, tsh);
        else
            printf("  %-4s preprocess %.2f | dialect %.2f | parse %.2f | spv-gen %.2f | spirv-opt%s %.2f | spv %zu B | reflect %.2f | spv->msl %.2f | msl %zu B | samplers %u ubo %u | SDL_CreateGPUShader %.2f ms\n",
                   f ? "frag" : "vert", s->gl.pre, s->gl.dialect, s->gl.parse, s->gl.gen, getenv("SPK_OPT") ? "(-O)" : "(off)", s->gl.opt, s->spv_bytes,
                   s->t_reflect, s->t_msl, s->msl_len, s->ri.num_samplers, s->ri.num_uniform_buffers, tsh);
        if (getenv("SPK_HLSL")) hlsl_route(s, f, f ? "frag" : "vert");
        if (!sh[f]) return;
    }
    double tp1, tp2;
    SDL_GPUGraphicsPipeline *p1 = make_pipeline(d, sh[0], sh[1], mesh, &tp1);
    SDL_GPUGraphicsPipeline *p2 = make_pipeline(d, sh[0], sh[1], mesh, &tp2);
    g_state_variant = 1; double tp3; SDL_GPUGraphicsPipeline *p3 = make_pipeline(d, sh[0], sh[1], mesh, &tp3); g_state_variant = 0;
    printf("  SDL_CreateGPUGraphicsPipeline: first %.2f ms, identical again in-process %.2f ms, same shaders with another blend/depth/cull/bias state %.2f ms\n", tp1, tp2, tp3);
    SDL_ReleaseGPUGraphicsPipeline(d, p3);
    double total_front = 0;
    if (!st[1].cached) total_front = st[1].gl.pre + st[1].gl.dialect + st[1].gl.parse + st[1].gl.gen + st[1].gl.opt + st[1].t_reflect + st[1].t_msl;
    if (total_front > 0) printf("  fragment front end (GLSL -> MSL, everything before Metal) total %.2f ms\n", total_front);
    SDL_ReleaseGPUGraphicsPipeline(d, p1); SDL_ReleaseGPUGraphicsPipeline(d, p2);
    SDL_ReleaseGPUShader(d, sh[0]); SDL_ReleaseGPUShader(d, sh[1]);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: chain <dumpdir> <cachedir> | chain srcs <dir of extracted engine GLSL bodies>\n"); return 2; }
    if (!strcmp(argv[1], "srcs")) {   // every extracted engine source, both stages, no pipeline: does the chain take it as written?
        SDL_GPUDevice *d = spk_device();
        if (!d || !SDL_ShaderCross_Init()) return 1;
        DIR *dr = opendir(argv[2]);
        struct dirent *e;
        while ((e = readdir(dr))) {
            if (!strstr(e->d_name, ".glsl")) continue;
            char p[700]; snprintf(p, sizeof p, "%s/%s", argv[2], e->d_name);
            char *src = spk_read(p, NULL);
            int has_v = strstr(src, "VERTEX") != NULL, has_f = strstr(src, "FRAGMENT") != NULL;
            printf("%-34s", e->d_name);
            for (int f = 0; f < 2; f++) {
                if (!(f ? has_f : has_v)) { printf(" | %s: (stage not in source)", f ? "frag" : "vert"); continue; }
                SpkGlTimes tm; size_t nw; SpkSamplers smp;
                unsigned *spv = spk_glsl_to_spv(src, f, 1, 0, &tm, &nw, &smp, NULL);
                if (!spv) { printf(" | %s: GLSL FAILED", f ? "frag" : "vert"); continue; }
                SDL_ShaderCross_GraphicsShaderMetadata *md = SDL_ShaderCross_ReflectGraphicsSPIRV((const Uint8 *)spv, nw * 4, 0);
                double tmsl; char *msl = spk_spv_to_msl(spv, nw, f, NULL, &tmsl);
                double tsh = 0; SDL_GPUShader *sh = msl ? spk_msl_shader(d, msl, f, &md->resource_info, &tsh) : NULL;
                printf(" | %s: %s (spv %zu B, msl %zu B, glsl->msl %.1f ms, Metal lib %.1f ms, samplers %u ubo %u)", f ? "frag" : "vert", sh ? "ok" : "METAL FAILED", nw * 4,
                       msl ? strlen(msl) : 0, tm.pre + tm.dialect + tm.parse + tm.gen + tmsl, tsh, md->resource_info.num_samplers, md->resource_info.num_uniform_buffers);
            }
            printf("\n");
        }
        return 0;
    }
    const char *dump = argv[1], *cache = argv[2];
    mkdir(cache, 0755);
    SDL_GPUDevice *d = spk_device();
    if (!d) return 1;
    if (!SDL_ShaderCross_Init()) { fprintf(stderr, "ShaderCross_Init: %s\n", SDL_GetError()); return 1; }
    printf("nonce=%s opt=%s\n", getenv("SPK_NONCE") ? getenv("SPK_NONCE") : "-", getenv("SPK_OPT") ? "on" : "off");
    run_pair(d, "trivial", kTrivVert, kTrivFrag, 0, 0, cache);
    char p[600];
    snprintf(p, sizeof p, "%s/kGLSL.glsl", dump);
    char *kgl = spk_read(p, NULL);
    // the "uber" program: the same body with no SPEC defines, so the TEV stage loop runs on uniforms (the fallback while a
    // specialised program is still being built)
    run_pair(d, "uber", kgl, kgl, 1, 1, cache);
    const char *pick[] = { "00", "02", "03", "04", "05", "07" };
    for (unsigned i = 0; i < sizeof pick / sizeof *pick; i++) {
        snprintf(p, sizeof p, "%s/fs_%s.glsl", dump, pick[i]);
        char *fs = spk_read(p, NULL);
        char nm[32]; snprintf(nm, sizeof nm, "tev%s", pick[i]);
        run_pair(d, nm, kgl, fs, 1, 1, cache);
        free(fs);
    }
    SDL_DestroyGPUDevice(d);
    return 0;
}
