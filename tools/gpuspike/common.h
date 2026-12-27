// Shared helpers of the SDL_GPU spike: timing, files, the GLSL -> SPIR-V step (glslang C API) with the
// "engine dialect" rewrite, and the SPIR-V -> MSL -> SDL_GPUShader step (SDL_ShaderCross).
#pragma once
#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3_shadercross/SDL_shadercross.h>
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double spk_ms(void) { return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); }

static char *spk_read(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) exit(2);
    b[n] = 0; fclose(f);
    if (len) *len = (size_t)n;
    return b;
}

static void spk_write(const char *path, const void *p, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); exit(2); }
    fwrite(p, 1, n, f); fclose(f);
}

// ---- tiny string builder
typedef struct { char *s; size_t n, cap; } SpkStr;
static void sp_add(SpkStr *b, const char *p, size_t n)
{
    if (b->n + n + 1 > b->cap) { b->cap = (b->n + n + 1) * 2; b->s = realloc(b->s, b->cap); }
    memcpy(b->s + b->n, p, n); b->n += n; b->s[b->n] = 0;
}
static void sp_puts(SpkStr *b, const char *p) { sp_add(b, p, strlen(p)); }

// ---- the dialect rewrite: the engine's GL-style source (loose uniforms, unlocated in/out, one body with VERTEX /
// FRAGMENT defines) after glslang's PREPROCESSOR has resolved the ifdefs, to Vulkan GLSL for SDL_GPU:
//   * `uniform <type> a, b[8];`    -> members of one std140 block   (vertex: set 1, fragment: set 3, binding 0)
//   * `uniform sampler2D x;`       -> layout(set = 0|2, binding = n)  (n in declaration order)
//   * `in/out <type> v;`           -> layout(location = n)            (n in declaration order; vertex outs and fragment ins
//                                                                       are declared in the same order in the source)
// Everything else (functions, consts, ivec4[12] const arrays, texelFetch, derivatives, discard) passes through.
typedef struct { char names[64][48]; int n; } SpkSamplers;

static char *spk_dialect(const char *pre, int frag, SpkSamplers *smp)
{
    SpkStr body = {0}, mem = {0};
    size_t header_end = (size_t)-1;
    int nsamp = 0, nin = 0, nout = 0;
    unsigned used_in = 0, used_out = 0;   // locations the source fixed itself: the automatic ones skip them
    for (const char *q = strstr(pre, "layout(location"); q; q = strstr(q + 1, "layout(location")) {
        const char *r = strchr(q, '='); if (!r) break;
        int n = atoi(r + 1); const char *c = strchr(r, ')'); if (!c) break;
        c++; while (*c == ' ') c++;
        if (n >= 0 && n < 32) { if (!strncmp(c, "in ", 3)) used_in |= 1u << n; else if (!strncmp(c, "out ", 4)) used_out |= 1u << n; }
    }
    static char seen[256][48]; int nseen = 0;
    if (smp) smp->n = 0;
    const char *p = pre;
    while (*p) {
        const char *e = strchr(p, '\n'); size_t len = e ? (size_t)(e - p) : strlen(p);
        const char *t = p; while (t < p + len && (*t == ' ' || *t == '\t')) t++;
        size_t tl = (size_t)(p + len - t);
        char line[1024];
        if (header_end == (size_t)-1 && tl > 0 && t[0] != '#') header_end = body.n;
        if (len >= sizeof line) { sp_add(&body, p, len); sp_puts(&body, "\n"); p += len + (e ? 1 : 0); continue; }
        if (tl > 8 && !strncmp(t, "uniform ", 8) && t[tl - 1] == ';') {
            memcpy(line, t + 8, tl - 8); line[tl - 9] = 0;       // "[prec] type a, b[8]"
            char *q = line;
            for (;;) {
                while (*q == ' ') q++;
                if (!strncmp(q, "highp ", 6)) q += 6; else if (!strncmp(q, "mediump ", 8)) q += 8; else if (!strncmp(q, "lowp ", 5)) q += 5; else break;
            }
            char type[32]; int k = 0; while (*q && *q != ' ' && k < 31) type[k++] = *q++; type[k] = 0;
            int is_samp = !strncmp(type, "sampler", 7);
            while (*q) {
                while (*q == ' ' || *q == ',') q++;
                if (!*q) break;
                char nm[48], full[64]; k = 0; while (*q && *q != ',' && *q != ' ' && k < 47) nm[k++] = *q++; nm[k] = 0;
                char base[48]; strcpy(base, nm); char *br = strchr(base, '['); if (br) *br = 0;
                int dup = 0; for (int i = 0; i < nseen; i++) if (!strcmp(seen[i], base)) dup = 1;
                if (dup) continue;
                strcpy(seen[nseen++], base);
                if (is_samp) {
                    char l[160]; snprintf(l, sizeof l, "layout(set = %d, binding = %d) uniform %s %s;\n", frag ? 2 : 0, nsamp, type, nm);
                    sp_puts(&body, l);
                    if (smp && smp->n < 64) strcpy(smp->names[smp->n++], base);
                    nsamp++;
                } else {
                    snprintf(full, sizeof full, "    %s %s;\n", type, nm);
                    sp_puts(&mem, full);
                }
            }
            sp_puts(&body, "\n");
        } else if (tl > 3 && (!strncmp(t, "in ", 3) || !strncmp(t, "out ", 4) || !strncmp(t, "flat in ", 8) || !strncmp(t, "flat out ", 9) ||
                              !strncmp(t, "smooth in ", 10) || !strncmp(t, "smooth out ", 11)) && t[tl - 1] == ';' && !memchr(t, '(', tl)) {
            // `[flat|smooth] in|out <type> a, b;` -> one located declaration per name
            memcpy(line, t, tl - 1); line[tl - 1] = 0;
            char *q = line; char interp[16] = "";
            if (!strncmp(q, "flat ", 5)) { strcpy(interp, "flat "); q += 5; } else if (!strncmp(q, "smooth ", 7)) { strcpy(interp, "smooth "); q += 7; }
            int isin = q[0] == 'i'; q += isin ? 3 : 4;
            while (*q == ' ') q++;
            char type[32]; int k = 0; while (*q && *q != ' ' && k < 31) type[k++] = *q++; type[k] = 0;
            int *cnt = isin ? &nin : &nout; unsigned used = isin ? used_in : used_out;
            while (*q) {
                while (*q == ' ' || *q == ',') q++;
                if (!*q) break;
                char nm[48]; k = 0; while (*q && *q != ',' && *q != ' ' && k < 47) nm[k++] = *q++; nm[k] = 0;
                while (used & (1u << *cnt)) (*cnt)++;
                char l[200]; snprintf(l, sizeof l, "layout(location = %d) %s%s %s %s;\n", (*cnt)++, interp, isin ? "in" : "out", type, nm);
                sp_puts(&body, l);
            }
        } else {
            sp_add(&body, p, len); sp_puts(&body, "\n");
        }
        p += len + (e ? 1 : 0);
    }
    if (header_end == (size_t)-1) header_end = body.n;
    SpkStr out = {0};
    sp_add(&out, body.s, header_end);
    if (mem.s) {   // (an empty block is a syntax error)
        char hd[128]; snprintf(hd, sizeof hd, "layout(std140, set = %d, binding = 0) uniform Params {\n", frag ? 3 : 1);
        sp_puts(&out, hd); sp_puts(&out, mem.s); sp_puts(&out, "};\n");
    }
    sp_add(&out, body.s + header_end, body.n - header_end);
    free(body.s); free(mem.s);
    return out.s;
}

// ---- GLSL -> SPIR-V through glslang's C API
typedef struct { double pre, dialect, parse, gen, opt; } SpkGlTimes;
unsigned *spk_spirv_opt(const unsigned *spv, size_t nwords, int level, size_t *out_words);

static int s_glslang_up;

// src: complete shader text WITHOUT #version. `convert`: apply the dialect rewrite (engine-style loose uniforms).
// `optimize`: run glslang's built-in spirv-opt pass. Returns malloc'd SPIR-V words (count in *nwords) or NULL.
static unsigned *spk_glsl_to_spv(const char *src, int frag, int convert, int optimize, SpkGlTimes *tm, size_t *nwords,
                                 SpkSamplers *smp, char **dialect_out)
{
    if (!s_glslang_up) { glslang_initialize_process(); s_glslang_up = 1; }
    SpkStr code = {0};
    sp_puts(&code, "#version 450\n");
    sp_puts(&code, frag ? "#define FRAGMENT 1\n" : "#define VERTEX 1\n#define gl_VertexID gl_VertexIndex\n#define gl_InstanceID gl_InstanceIndex\n");
    sp_puts(&code, src);
    glslang_input_t in = {0};
    in.language = GLSLANG_SOURCE_GLSL;
    in.stage = frag ? GLSLANG_STAGE_FRAGMENT : GLSLANG_STAGE_VERTEX;
    in.client = GLSLANG_CLIENT_VULKAN;
    in.client_version = GLSLANG_TARGET_VULKAN_1_0;
    in.target_language = GLSLANG_TARGET_SPV;
    in.target_language_version = GLSLANG_TARGET_SPV_1_0;
    in.code = code.s;
    in.default_version = 450;
    in.default_profile = GLSLANG_NO_PROFILE;
    in.messages = (glslang_messages_t)(GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT);
    in.resource = glslang_default_resource();
    double t0 = spk_ms();
    glslang_shader_t *sh = glslang_shader_create(&in);
    glslang_shader_set_entry_point(sh, "main");
    char *dia = NULL;
    if (tm) memset(tm, 0, sizeof *tm);
    // (the C API's parse() compiles the PREPROCESSED text: without glslang_shader_preprocess it is empty and the link
    // fails with "Missing entry point")
    if (!glslang_shader_preprocess(sh, &in)) { fprintf(stderr, "preprocess: %s\n%s\n", glslang_shader_get_info_log(sh), glslang_shader_get_info_debug_log(sh)); return NULL; }
    double t1 = spk_ms(); if (tm) tm->pre = t1 - t0;
    t0 = t1;
    if (convert) {
        dia =spk_dialect(glslang_shader_get_preprocessed_code(sh), frag, smp);
        glslang_shader_set_preprocessed_code(sh, dia);
        double t2 = spk_ms(); if (tm) tm->dialect = t2 - t1;
        t0 = t2;
    }
    if (!glslang_shader_parse(sh, &in)) {
        fprintf(stderr, "parse: %s\n%s\n", glslang_shader_get_info_log(sh), glslang_shader_get_info_debug_log(sh));
        if (dia) spk_write("/tmp/smashengine/gpuspike/failed_dialect.glsl", dia, strlen(dia));
        return NULL;
    }
    double t3 = spk_ms(); if (tm) tm->parse = t3 - t0;
    glslang_program_t *pr = glslang_program_create();
    glslang_program_add_shader(pr, sh);
    if (!glslang_program_link(pr, GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT)) {
        fprintf(stderr, "link: %s\n%s\n", glslang_program_get_info_log(pr), glslang_program_get_info_debug_log(pr));
        return NULL;
    }
    glslang_spv_options_t so = {0};
    (void)optimize;
    so.strip_debug_info = true; so.disable_optimizer = true;   // (glslang's own opt hook changed nothing here: same bytes)
    glslang_program_SPIRV_generate_with_options(pr, in.stage, &so);
    size_t n = glslang_program_SPIRV_get_size(pr);
    unsigned *w = malloc(n * 4);
    glslang_program_SPIRV_get(pr, w);
    if (tm) tm->gen = spk_ms() - t3;
    if (optimize) {   // SPIRV-Tools -O (1: performance passes, 2: size passes), see spvopt.cpp
        size_t on = 0; double to = spk_ms();
        unsigned *o = spk_spirv_opt(w, n, optimize, &on);
        if (o) { free(w); w = o; n = on; }
        if (tm) tm->opt = spk_ms() - to;
    }
    *nwords = n;
    glslang_program_delete(pr); glslang_shader_delete(sh);
    free(code.s);
    if (dialect_out) *dialect_out = dia; else free(dia);
    return w;
}

// ---- SPIR-V -> MSL (SDL_ShaderCross); returns an SDL_malloc'd string
static char *spk_spv_to_msl(const unsigned *spv, size_t nwords, int frag, const char *msl_version, double *t_ms)
{
    SDL_ShaderCross_SPIRV_Info si = {0};
    si.bytecode = (const Uint8 *)spv; si.bytecode_size = nwords * 4;
    si.entrypoint = "main";
    si.shader_stage = frag ? SDL_SHADERCROSS_SHADERSTAGE_FRAGMENT : SDL_SHADERCROSS_SHADERSTAGE_VERTEX;
    if (msl_version || getenv("SPK_CULL")) { si.props = SDL_CreateProperties(); if (msl_version) SDL_SetStringProperty(si.props, SDL_SHADERCROSS_PROP_SPIRV_MSL_VERSION_STRING, msl_version);
        if (getenv("SPK_CULL")) SDL_SetBooleanProperty(si.props, SDL_SHADERCROSS_PROP_SHADER_CULL_UNUSED_BINDINGS_BOOLEAN, true); }
    double t0 = spk_ms();
    char *msl = SDL_ShaderCross_TranspileMSLFromSPIRV(&si);
    if (t_ms) *t_ms = spk_ms() - t0;
    if (si.props) SDL_DestroyProperties(si.props);
    if (!msl) fprintf(stderr, "transpile: %s\n", SDL_GetError());
    return msl;
}

// SDL_GPUShader from MSL text (the Metal driver compiles it with newLibraryWithSource here)
static SDL_GPUShader *spk_msl_shader(SDL_GPUDevice *dev, const char *msl, int frag, const SDL_ShaderCross_GraphicsShaderResourceInfo *ri,
                                     double *t_ms)
{
    SDL_GPUShaderCreateInfo ci = {0};
    ci.code = (const Uint8 *)msl; ci.code_size = strlen(msl) + 1;
    ci.entrypoint = "main0";
    ci.format = SDL_GPU_SHADERFORMAT_MSL;
    ci.stage = frag ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    ci.num_samplers = ri->num_samplers; ci.num_storage_textures = ri->num_storage_textures;
    ci.num_storage_buffers = ri->num_storage_buffers; ci.num_uniform_buffers = ri->num_uniform_buffers;
    double t0 = spk_ms();
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &ci);
    if (t_ms) *t_ms = spk_ms() - t0;
    if (!s) fprintf(stderr, "SDL_CreateGPUShader: %s\n", SDL_GetError());
    return s;
}

static SDL_GPUDevice *spk_device(void)
{
    // SDL_CreateGPUDevice insists on an initialised video subsystem AND (Metal's PrepareDriver) on a video driver that
    // has Metal_CreateView, which only "cocoa" does: "dummy" and "offscreen" give "No supported SDL_GPU backend found".
    // Cocoa video init creates no window; MAC_BACKGROUND_APP keeps it an accessory app (no Dock icon, no activation).
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return NULL; }
    SDL_GPUDevice *d = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB, false, NULL);
    if (!d) fprintf(stderr, "SDL_CreateGPUDevice: %s\n", SDL_GetError());
    return d;
}

// offscreen colour + depth
typedef struct { SDL_GPUTexture *col, *dep; int w, h; SDL_GPUTextureFormat cf, df; } SpkRT;
static SpkRT spk_rt(SDL_GPUDevice *d, int w, int h, SDL_GPUTextureFormat cf, SDL_GPUTextureFormat df)
{
    SpkRT r = { .w = w, .h = h, .cf = cf, .df = df };
    SDL_GPUTextureCreateInfo ci = {0};
    ci.type = SDL_GPU_TEXTURETYPE_2D; ci.format = cf; ci.width = (Uint32)w; ci.height = (Uint32)h; ci.layer_count_or_depth = 1; ci.num_levels = 1;
    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    r.col = SDL_CreateGPUTexture(d, &ci);
    if (df != SDL_GPU_TEXTUREFORMAT_INVALID) {
        ci.format = df; ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        r.dep = SDL_CreateGPUTexture(d, &ci);
    }
    if (!r.col) fprintf(stderr, "rt: %s\n", SDL_GetError());
    return r;
}

// copy a colour texture to the CPU (blocking); returns malloc'd bytes
static void *spk_readback(SDL_GPUDevice *d, SDL_GPUTexture *t, int w, int h, int bpp, double *t_ms)
{
    double t0 = spk_ms();
    SDL_GPUTransferBufferCreateInfo tb = { SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, (Uint32)(w * h * bpp), 0 };
    SDL_GPUTransferBuffer *buf = SDL_CreateGPUTransferBuffer(d, &tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(d);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureRegion reg = {0}; reg.texture = t; reg.w = (Uint32)w; reg.h = (Uint32)h; reg.d = 1;
    SDL_GPUTextureTransferInfo ti = {0}; ti.transfer_buffer = buf; ti.pixels_per_row = (Uint32)w; ti.rows_per_layer = (Uint32)h;
    SDL_DownloadFromGPUTexture(cp, &reg, &ti);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
    SDL_WaitForGPUFences(d, true, &f, 1);
    SDL_ReleaseGPUFence(d, f);
    void *m = SDL_MapGPUTransferBuffer(d, buf, false);
    void *out = malloc((size_t)w * h * bpp);
    memcpy(out, m, (size_t)w * h * bpp);
    SDL_UnmapGPUTransferBuffer(d, buf);
    SDL_ReleaseGPUTransferBuffer(d, buf);
    if (t_ms) *t_ms = spk_ms() - t0;
    return out;
}
