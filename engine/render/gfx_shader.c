// gfx_shader.c — GLSL body -> SPIR-V -> SDL_GPUShader, with a disk cache and worker threads (gfx_shader.h).
#ifdef SM_GPU
#include "gfx_shader.h"

#include <SDL3/SDL.h>
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <spirv_cross/spirv_cross_c.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define COBJMACROS
#include <d3dcompiler.h>
#endif

#include "gfx_dialect.h"
#include "gfx_gpu.h"
#include "sm_assets.h"
#include "sm_cache.h"

// SPIRV-Tools (gfx_spvopt.cpp)
unsigned *gfx_spirv_optimize(const unsigned *spv, size_t nwords, size_t *out_words);

// Metal's shaders are the MSL SPIRV-Cross writes: 1.2 is what the spike ran on (M4) and is the oldest that has everything used.
#define MSL_VERSION SPVC_MAKE_MSL_VERSION(1, 2, 0)
#define MAX_UNIFORM_PUSH 32768   // SDL 3.4.10 overruns its pool slot above this (docs/sdl_gpu_spike.md Q8.5)
#define CACHE_PAYLOAD_MAGIC 0x31505347u   // "GSP1"

#ifndef GFX_SHADER_OPT_DEFAULT
#define GFX_SHADER_OPT_DEFAULT 1   // measured in docs/sdl_gpu_port.md (phase 1): worth its cost off the frame path
#endif

static f64 now_ms(void) { return (f64)SDL_GetPerformanceCounter() * 1000.0 / (f64)SDL_GetPerformanceFrequency(); }

bool gfx_shader_optimize_default(void)
{
    const char *e = SDL_getenv("SM_GFX_SPVOPT");
    if (e && e[0]) return e[0] != '0';
    return GFX_SHADER_OPT_DEFAULT != 0;
}

// ---- worker pool -------------------------------------------------------------------------------------

typedef struct Work {
    GfxWorkFn fn;
    void *arg;
    struct Work *next;
} Work;

static struct {
    SDL_Mutex *mu;
    SDL_Condition *cv;
    Work *head, *tail;
    Work *lhead, *ltail;   // gfx_work_submit_low's
    int nlow, maxlow;      // low work running, its limit
    SDL_Thread *thr[8];
    int nthr;
    bool quit;
} g_pool;
static SDL_InitState g_pool_init;

static int worker_main(void *unused)
{
    (void)unused;
    for (;;) {
        SDL_LockMutex(g_pool.mu);
        while (!g_pool.head && !(g_pool.lhead && g_pool.nlow < g_pool.maxlow) && !g_pool.quit) SDL_WaitCondition(g_pool.cv, g_pool.mu);
        Work *w = g_pool.head;
        bool low = false;
        if (w) {
            g_pool.head = w->next;
            if (!g_pool.head) g_pool.tail = NULL;
        } else if (g_pool.lhead && g_pool.nlow < g_pool.maxlow && !g_pool.quit) {
            w = g_pool.lhead, low = true;
            g_pool.lhead = w->next;
            if (!g_pool.lhead) g_pool.ltail = NULL;
            g_pool.nlow++;
        }
        bool quit = g_pool.quit && !w;
        SDL_UnlockMutex(g_pool.mu);
        if (quit) return 0;
        if (low) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
        w->fn(w->arg);
        SDL_free(w);
        if (low) {
            SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_NORMAL);
            SDL_LockMutex(g_pool.mu);
            g_pool.nlow--;
            SDL_BroadcastCondition(g_pool.cv);   // (another low one may start now)
            SDL_UnlockMutex(g_pool.mu);
        }
    }
}

static void pool_up(void)
{
    if (SDL_ShouldInit(&g_pool_init)) {
        g_pool.mu = SDL_CreateMutex();
        g_pool.cv = SDL_CreateCondition();
        const char *e = SDL_getenv("SM_GFX_WORKERS");
        int n = e && e[0] ? SDL_atoi(e) : SDL_GetNumLogicalCPUCores() - 2;
        g_pool.nthr = n < 1 ? 1 : n > 8 ? 8 : n;
        g_pool.maxlow = g_pool.nthr / 2 < 1 ? 1 : g_pool.nthr / 2;
        for (int i = 0; i < g_pool.nthr; i++) g_pool.thr[i] = SDL_CreateThread(worker_main, "gfx shader", NULL);
        SDL_SetInitialized(&g_pool_init, true);
    }
}

static void submit(GfxWorkFn fn, void *arg, bool low)
{
    pool_up();
    Work *w = SDL_calloc(1, sizeof *w);
    if (!w) return;
    w->fn = fn, w->arg = arg;
    SDL_LockMutex(g_pool.mu);
    Work **head = low ? &g_pool.lhead : &g_pool.head, **tail = low ? &g_pool.ltail : &g_pool.tail;
    if (*tail) (*tail)->next = w;
    else *head = w;
    *tail = w;
    SDL_SignalCondition(g_pool.cv);
    SDL_UnlockMutex(g_pool.mu);
}

void gfx_work_submit(GfxWorkFn fn, void *arg) { submit(fn, arg, false); }
void gfx_work_submit_low(GfxWorkFn fn, void *arg) { submit(fn, arg, true); }

// ---- glslang -----------------------------------------------------------------------------------------

static SDL_InitState g_glslang_init;

static void glslang_up(void)
{
    if (SDL_ShouldInit(&g_glslang_init)) {
        glslang_initialize_process();
        SDL_SetInitialized(&g_glslang_init, true);
    }
}

void gfx_shader_shutdown(void)
{
    if (SDL_ShouldQuit(&g_pool_init)) {
        SDL_LockMutex(g_pool.mu);
        g_pool.quit = true;
        SDL_BroadcastCondition(g_pool.cv);
        SDL_UnlockMutex(g_pool.mu);
        for (int i = 0; i < g_pool.nthr; i++) SDL_WaitThread(g_pool.thr[i], NULL);
        SDL_DestroyCondition(g_pool.cv);
        SDL_DestroyMutex(g_pool.mu);
        memset(&g_pool, 0, sizeof g_pool);
    }
    if (SDL_ShouldQuit(&g_glslang_init)) glslang_finalize_process();
}

static void set_err(char *err, size_t n, const char *what, const char *a, const char *b)
{
    snprintf(err, n, "%s: %.300s%s%.300s", what, a ? a : "", b && b[0] ? "\n" : "", b ? b : "");
}

// The stage's source: prelude + defines + body. Returns malloc'd text.
// GL-clip bodies (defines contain SM_GL_CLIP): the body was written for GL's clip volume (z in -1..1); SDL_GPU's is 0..1,
// so the vertex stage's main() is renamed and a wrapper maps z = (z + w) * 0.5 after it. That is the one place the clip
// difference lives, so bodies stay shared with the GL backend. Clip y is up on Metal as on GL, so a pass that draws to the
// screen needs nothing more.
// SM_RT_FLIP (phase 2b): the pass draws into a render target that is later SAMPLED (or read back). A GL target's row 0 is the
// bottom of its image, SDL_GPU's the top, so the wrapper also negates clip y: the target's memory then holds what GL's does
// (v = 0 at row 0), and every shader that samples it, and gl_FragCoord, stay as written for GL. A pass that draws to a
// natural-orientation target (the screen, the CSS canvas) leaves SM_RT_FLIP off; a body can tell by
// `#if defined(SM_GPU_BACKEND) && !defined(SM_RT_FLIP)` (gl_FragCoord.y counts from the top there; dFdy has the opposite sign).
static char *stage_source(const GfxShaderDesc *d, GfxStage st)
{
    const char *def = d->defines ? d->defines : "";
    const bool glclip = st == GFX_STAGE_VERTEX && strstr(def, "SM_GL_CLIP") != NULL;
    const bool rtflip = st == GFX_STAGE_VERTEX && strstr(def, "SM_RT_FLIP") != NULL;
    const bool wrap = glclip || rtflip;
    const char *pre = st == GFX_STAGE_VERTEX
                          ? "#version 450\n#define VERTEX 1\n#define SM_GPU_BACKEND 1\n#define gl_VertexID gl_VertexIndex\n#define gl_InstanceID gl_InstanceIndex\n"
                          : "#version 450\n#define FRAGMENT 1\n#define SM_GPU_BACKEND 1\n";
    const char *ren = wrap ? "#define main sm_gl_main\n" : "";
    const char *post = !wrap ? ""
                       : glclip && rtflip ? "\n#undef main\nvoid main() { sm_gl_main(); gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5; gl_Position.y = -gl_Position.y; }\n"
                       : glclip           ? "\n#undef main\nvoid main() { sm_gl_main(); gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5; }\n"
                                          : "\n#undef main\nvoid main() { sm_gl_main(); gl_Position.y = -gl_Position.y; }\n";
    size_t n = strlen(pre) + strlen(def) + strlen(ren) + strlen(d->source) + strlen(post) + 1;
    char *s = malloc(n);
    if (s) snprintf(s, n, "%s%s%s%s%s", pre, def, ren, d->source, post);
    return s;
}

// GLSL -> (dialect rewrite) -> SPIR-V words with names. generate=false stops after the rewrite (to learn the vertex
// stage's varying locations for a fragment stage that has to be compiled alone). Returns malloc'd words.
static bool glsl_front(const GfxShaderDesc *d, GfxStage st, const GfxDialectInfo *vsi, GfxDialectInfo *dia, bool generate,
                       u32 **words, size_t *nwords, char *err, size_t errn)
{
    glslang_up();
    char *code = stage_source(d, st);
    if (!code) return false;
    glslang_input_t in;
    memset(&in, 0, sizeof in);
    in.language = GLSLANG_SOURCE_GLSL;
    in.stage = st == GFX_STAGE_VERTEX ? GLSLANG_STAGE_VERTEX : GLSLANG_STAGE_FRAGMENT;
    in.client = GLSLANG_CLIENT_VULKAN;
    in.client_version = GLSLANG_TARGET_VULKAN_1_0;
    in.target_language = GLSLANG_TARGET_SPV;
    in.target_language_version = GLSLANG_TARGET_SPV_1_0;
    in.code = code;
    in.default_version = 450;
    in.default_profile = GLSLANG_NO_PROFILE;
    in.messages = (glslang_messages_t)(GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT);
    in.resource = glslang_default_resource();
    bool ok = false;
    char *rewritten = NULL;
    glslang_shader_t *sh = glslang_shader_create(&in);
    glslang_program_t *pr = NULL;
    glslang_shader_set_entry_point(sh, "main");
    // (the C API's parse() compiles the PREPROCESSED text: without a preprocess it is empty and the link says "Missing entry point")
    if (!glslang_shader_preprocess(sh, &in)) {
        set_err(err, errn, "preprocess", glslang_shader_get_info_log(sh), glslang_shader_get_info_debug_log(sh));
        goto done;
    }
    rewritten = gfx_dialect_rewrite(glslang_shader_get_preprocessed_code(sh), st == GFX_STAGE_FRAGMENT, vsi, dia);
    if (!rewritten) {
        set_err(err, errn, "dialect rewrite", dia->error, NULL);
        goto done;
    }
    if (!generate) {
        ok = true;
        goto done;
    }
    glslang_shader_set_preprocessed_code(sh, rewritten);
    if (!glslang_shader_parse(sh, &in)) {
        set_err(err, errn, "parse", glslang_shader_get_info_log(sh), glslang_shader_get_info_debug_log(sh));
        goto done;
    }
    pr = glslang_program_create();
    glslang_program_add_shader(pr, sh);
    if (!glslang_program_link(pr, GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT)) {
        set_err(err, errn, "link", glslang_program_get_info_log(pr), glslang_program_get_info_debug_log(pr));
        goto done;
    }
    glslang_spv_options_t so;
    memset(&so, 0, sizeof so);
    so.disable_optimizer = true;   // (SPIRV-Tools does the optimising, as a separate, switchable step)
    glslang_program_SPIRV_generate_with_options(pr, in.stage, &so);
    size_t n = glslang_program_SPIRV_get_size(pr);
    u32 *w = malloc(n * 4);
    if (!w) goto done;
    glslang_program_SPIRV_get(pr, w);
    *words = w;
    *nwords = n;
    ok = true;
done:
    if (pr) glslang_program_delete(pr);
    glslang_shader_delete(sh);
    free(rewritten);
    free(code);
    return ok;
}

// ---- SPIRV-Cross: reflection and MSL -----------------------------------------------------------------

typedef struct Cross {
    spvc_context ctx;
    spvc_compiler comp;
    spvc_resources active;   // the resources the entry point actually uses
} Cross;

static bool cross_open(Cross *c, const u32 *w, size_t n, spvc_backend backend, char *err, size_t errn)
{
    memset(c, 0, sizeof *c);
    if (spvc_context_create(&c->ctx) != SPVC_SUCCESS) return false;
    spvc_parsed_ir ir;
    if (spvc_context_parse_spirv(c->ctx, w, n, &ir) != SPVC_SUCCESS ||
        spvc_context_create_compiler(c->ctx, backend, ir, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &c->comp) != SPVC_SUCCESS) {
        set_err(err, errn, "SPIRV-Cross", spvc_context_get_last_error_string(c->ctx), NULL);
        spvc_context_destroy(c->ctx);
        return false;
    }
    spvc_set set;
    if (spvc_compiler_get_active_interface_variables(c->comp, &set) != SPVC_SUCCESS ||
        spvc_compiler_create_shader_resources_for_active_variables(c->comp, &c->active, set) != SPVC_SUCCESS) {
        set_err(err, errn, "SPIRV-Cross resources", spvc_context_get_last_error_string(c->ctx), NULL);
        spvc_context_destroy(c->ctx);
        return false;
    }
    return true;
}

static void cross_close(Cross *c) { spvc_context_destroy(c->ctx); }

static void copy_name(char *dst, const char *src, u32 binding)
{
    if (src && src[0]) snprintf(dst, GFX_SHADER_NAME, "%s", src);
    else snprintf(dst, GFX_SHADER_NAME, "binding%u", binding);   // (names stripped)
}

// Samplers, and the uniform block's members and size, of a module. `all` lists every declared sampler; `used` is set from
// the entry point's active resources.
static bool reflect(const u32 *w, size_t n, GfxStageInfo *info, char *err, size_t errn)
{
    memset(info, 0, sizeof *info);
    Cross c;
    if (!cross_open(&c, w, n, SPVC_BACKEND_NONE, err, errn)) return false;
    spvc_resources all;
    spvc_compiler_create_shader_resources(c.comp, &all);
    const spvc_reflected_resource *list, *act;
    size_t cnt, nact;
    spvc_resources_get_resource_list_for_type(all, SPVC_RESOURCE_TYPE_SAMPLED_IMAGE, &list, &cnt);
    spvc_resources_get_resource_list_for_type(c.active, SPVC_RESOURCE_TYPE_SAMPLED_IMAGE, &act, &nact);
    for (size_t i = 0; i < cnt && info->nsamplers < GFX_SHADER_MAX_SAMPLERS; i++) {
        GfxSamplerSlot *s = &info->samplers[info->nsamplers++];
        s->binding = spvc_compiler_get_decoration(c.comp, list[i].id, SpvDecorationBinding);
        copy_name(s->name, list[i].name, s->binding);
        for (size_t j = 0; j < nact; j++)
            if (act[j].id == list[i].id) s->used = true;
        if (s->used && s->binding + 1 > info->num_samplers) info->num_samplers = s->binding + 1;
    }
    spvc_resources_get_resource_list_for_type(all, SPVC_RESOURCE_TYPE_UNIFORM_BUFFER, &list, &cnt);
    if (cnt > 1) {
        set_err(err, errn, "more than one uniform block", "", NULL);
        cross_close(&c);
        return false;
    }
    if (cnt == 1) {
        spvc_type st = spvc_compiler_get_type_handle(c.comp, list[0].base_type_id);
        size_t sz = 0;
        spvc_compiler_get_declared_struct_size(c.comp, st, &sz);
        info->num_uniform_buffers = 1;
        info->uniform_size = ((u32)sz + 15u) & ~15u;   // (Metal reads the whole std140 struct: push whole 16-byte rows)
        unsigned nm = spvc_type_get_num_member_types(st);
        for (unsigned i = 0; i < nm && info->nuniforms < GFX_SHADER_MAX_UNIFORMS; i++) {
            GfxUniformMember *m = &info->uniforms[info->nuniforms++];
            unsigned off = 0;
            size_t msz = 0;
            spvc_compiler_type_struct_member_offset(c.comp, st, i, &off);
            spvc_compiler_get_declared_struct_member_size(c.comp, st, i, &msz);
            m->offset = (u32)off, m->size = (u32)msz;
            const char *nmn = spvc_compiler_get_member_name(c.comp, list[0].base_type_id, i);
            snprintf(m->name, sizeof m->name, "%s", nmn && nmn[0] ? nmn : "?");
        }
    }
    cross_close(&c);
    return true;
}

// The optimiser drops unused samplers: the optimised module's samplers say which of the declared ones survive.
static void mark_used_from(GfxStageInfo *info, const GfxStageInfo *opt)
{
    info->num_samplers = 0;
    for (u32 i = 0; i < info->nsamplers; i++) {
        GfxSamplerSlot *s = &info->samplers[i];
        bool keep = false;
        for (u32 j = 0; j < opt->nsamplers; j++)
            if (opt->samplers[j].binding == s->binding && opt->samplers[j].used) keep = true;
        s->used = keep;
        if (keep && s->binding + 1 > info->num_samplers) info->num_samplers = s->binding + 1;
    }
}

// SPIR-V -> MSL for SDL_GPU's Metal driver: sampler k of a stage is texture(k) and sampler(k); the stage's uniform block is
// buffer(0) (SDL_ShaderCross' scheme, with no storage buffers yet). Returns malloc'd text.
static char *spirv_to_msl(const u32 *w, size_t n, char *err, size_t errn)
{
    Cross c;
    if (!cross_open(&c, w, n, SPVC_BACKEND_MSL, err, errn)) return NULL;
    spvc_compiler_options opts;
    spvc_compiler_create_compiler_options(c.comp, &opts);
    spvc_compiler_options_set_uint(opts, SPVC_COMPILER_OPTION_MSL_VERSION, MSL_VERSION);
    spvc_compiler_install_compiler_options(c.comp, opts);
    SpvExecutionModel model = spvc_compiler_get_execution_model(c.comp);
    const spvc_reflected_resource *list;
    size_t cnt;
    spvc_resources_get_resource_list_for_type(c.active, SPVC_RESOURCE_TYPE_SAMPLED_IMAGE, &list, &cnt);
    for (size_t i = 0; i < cnt; i++) {
        spvc_msl_resource_binding_2 b;
        spvc_msl_resource_binding_init_2(&b);
        b.stage = model;
        b.desc_set = spvc_compiler_get_decoration(c.comp, list[i].id, SpvDecorationDescriptorSet);
        b.binding = spvc_compiler_get_decoration(c.comp, list[i].id, SpvDecorationBinding);
        b.count = 1;
        b.msl_texture = b.msl_sampler = b.binding;
        spvc_compiler_msl_add_resource_binding_2(c.comp, &b);
    }
    spvc_resources_get_resource_list_for_type(c.active, SPVC_RESOURCE_TYPE_UNIFORM_BUFFER, &list, &cnt);
    for (size_t i = 0; i < cnt; i++) {
        spvc_msl_resource_binding_2 b;
        spvc_msl_resource_binding_init_2(&b);
        b.stage = model;
        b.desc_set = spvc_compiler_get_decoration(c.comp, list[i].id, SpvDecorationDescriptorSet);
        b.binding = spvc_compiler_get_decoration(c.comp, list[i].id, SpvDecorationBinding);
        b.count = 1;
        b.msl_buffer = b.binding;
        spvc_compiler_msl_add_resource_binding_2(c.comp, &b);
    }
    const char *src = NULL;
    char *res = NULL;
    if (spvc_compiler_compile(c.comp, &src) == SPVC_SUCCESS) res = strdup(src);
    else set_err(err, errn, "SPIR-V to MSL", spvc_context_get_last_error_string(c.ctx), NULL);
    cross_close(&c);
    return res;
}

// SPIR-V -> HLSL (shader model 5.1) -> DXBC for SDL_GPU's D3D12 driver (Windows only). The dialect's descriptor sets are SDL_GPU's
// (vertex: samplers set 0, uniforms set 1; fragment: samplers set 2, uniforms set 3), and SPIRV-Cross at SM 5.1 writes set N binding
// k as register(tk / sk / bk, spaceN): exactly SDL's D3D12 register scheme, so no remapping. Vertex inputs and varyings are
// TEXCOORD<location> (SPIRV-Cross's default, what SDL's D3D12 input layout names). The compiler is the system's d3dcompiler_47.dll
// (part of Windows 10 and 11), loaded on first use: nothing to ship. Returns malloc'd bytecode.
static char *spirv_to_hlsl(const u32 *w, size_t n, char *err, size_t errn)
{
    Cross c;
    if (!cross_open(&c, w, n, SPVC_BACKEND_HLSL, err, errn)) return NULL;
    spvc_compiler_options opts;
    spvc_compiler_create_compiler_options(c.comp, &opts);
    spvc_compiler_options_set_uint(opts, SPVC_COMPILER_OPTION_HLSL_SHADER_MODEL, 51);
    spvc_compiler_install_compiler_options(c.comp, opts);
    const char *src = NULL;
    char *res = NULL;
    if (spvc_compiler_compile(c.comp, &src) == SPVC_SUCCESS) res = strdup(src);
    else set_err(err, errn, "SPIR-V to HLSL", spvc_context_get_last_error_string(c.ctx), NULL);
    cross_close(&c);
    return res;
}

// The body of `struct NAME { ... };` in SPIRV-Cross's HLSL: [*b, *e) holds the member lines. False if absent.
static bool hlsl_struct(const char *src, const char *name, const char **b, const char **e)
{
    const char *p = strstr(src, name);
    if (!p || !(p = strchr(p, '{'))) return false;
    const char *q = strstr(p, "\n};");
    if (!q) return false;
    *b = p + 1, *e = q + 1;
    return true;
}

// A member line's semantic (after the last ':'), trimmed, into out.
static void hlsl_semantic(const char *l, const char *le, char *out, size_t n)
{
    const char *c = NULL;
    for (const char *p = l; p < le; p++)
        if (*p == ':') c = p;
    out[0] = 0;
    if (!c) return;
    c++;
    while (c < le && *c == ' ') c++;
    size_t k = 0;
    while (c < le && *c != ';' && *c != ' ' && k + 1 < n) out[k++] = *c++;
    out[k] = 0;
}

// D3D links a pixel shader's input signature to the vertex shader's output register by register: the pixel shader may leave out only
// TRAILING elements. SPIRV-Cross writes each stage's own interface (a varying the fragment stage never reads, or its optimiser dropped,
// is absent; HLSL ignores its output masks), so the pixel shader's input struct is rebuilt here in the vertex output's order: its own
// member for each semantic it reads, the vertex shader's declaration (renamed, never read) for each it doesn't, then its remaining
// members (system values the rasteriser makes: SV_IsFrontFace). Returns malloc'd text, or NULL to keep the fragment HLSL as it is.
static char *hlsl_link(const char *vs, const char *fs)
{
    const char *vb, *ve, *fb, *fe;
    if (!hlsl_struct(vs, "struct SPIRV_Cross_Output", &vb, &ve) || !hlsl_struct(fs, "struct SPIRV_Cross_Input", &fb, &fe)) return NULL;
    size_t cap = strlen(fs) + (size_t)(ve - vb) * 2 + 256;
    char *out = malloc(cap);
    if (!out) return NULL;
    size_t n = 0;
    memcpy(out, fs, (size_t)(fb - fs));
    n = (size_t)(fb - fs);
    out[n++] = '\n';
    bool used[64] = { false };
    int pad = 0;
    for (const char *l = vb; l < ve;) {
        const char *le = memchr(l, '\n', (size_t)(ve - l));
        if (!le) le = ve;
        char sem[64];
        hlsl_semantic(l, le, sem, sizeof sem);
        if (sem[0]) {
            bool found = false;
            int idx = 0;
            for (const char *m = fb; m < fe; idx++) {
                const char *me = memchr(m, '\n', (size_t)(fe - m));
                if (!me) me = fe;
                char ms[64];
                hlsl_semantic(m, me, ms, sizeof ms);
                if (ms[0] && !strcmp(ms, sem) && idx < 64) {
                    n += (size_t)snprintf(out + n, cap - n, "%.*s\n", (int)(me - m), m);
                    used[idx] = true;
                    found = true;
                    break;
                }
                m = me + 1;
            }
            if (!found && strncmp(sem, "SV_", 3) != 0) {   // (a missing SV_Position at the end is a trailing omission: fine)
                // the vertex shader's member, its name made unique: `    <mods> <type> <name> : <SEM>;`
                const char *colon = l;
                for (const char *p = l; p < le; p++)
                    if (*p == ':') colon = p;
                const char *ne = colon;
                while (ne > l && ne[-1] == ' ') ne--;
                const char *nb = ne;
                while (nb > l && nb[-1] != ' ') nb--;
                n += (size_t)snprintf(out + n, cap - n, "%.*s sm_unread%d : %s;\n", (int)(nb - l), l, pad++, sem);
            }
        }
        l = le + 1;
    }
    int idx = 0;
    for (const char *m = fb; m < fe; idx++) {   // the pixel shader's members not matched above
        const char *me = memchr(m, '\n', (size_t)(fe - m));
        if (!me) me = fe;
        if (!(idx < 64 && used[idx]) && me > m && memchr(m, ':', (size_t)(me - m))) n += (size_t)snprintf(out + n, cap - n, "%.*s\n", (int)(me - m), m);
        m = me + 1;
    }
    snprintf(out + n, cap - n, "%s", fe);
    return out;
}

#ifdef _WIN32
typedef HRESULT(WINAPI *D3DCompileFn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT,
                                      ID3DBlob **, ID3DBlob **);
static D3DCompileFn g_d3dcompile;
static SDL_InitState g_d3dc_init;

static D3DCompileFn d3dcompile_fn(void)
{
    if (SDL_ShouldInit(&g_d3dc_init)) {
        SDL_SharedObject *so = SDL_LoadObject("d3dcompiler_47.dll");
        g_d3dcompile = so ? (D3DCompileFn)SDL_LoadFunction(so, "D3DCompile") : NULL;
        if (!g_d3dcompile) SDL_Log("gfx: d3dcompiler_47.dll / D3DCompile not found: no D3D12 shaders");
        SDL_SetInitialized(&g_d3dc_init, true);
    }
    return g_d3dcompile;
}

// The compiler's identity for the DXBC cache: the loaded d3dcompiler_47.dll's path, size and write time (a Windows update that
// replaces it builds every shader again). 0 when it can't be told (nothing is cached then).
static u64 g_d3dc_id;
static u64 d3dcompiler_id(void)
{
    if (g_d3dc_id) return g_d3dc_id;
    HMODULE h = GetModuleHandleA("d3dcompiler_47.dll");
    char path[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!h || !GetModuleFileNameA(h, path, sizeof path) || !GetFileAttributesExA(path, GetFileExInfoStandard, &fa)) return 0;
    u64 id = sm_hash64(path, strlen(path), 0x64786263ull);
    id = sm_cache_mix(id, ((u64)fa.nFileSizeHigh << 32) | fa.nFileSizeLow);
    id = sm_cache_mix(id, ((u64)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime);
    return g_d3dc_id = id;
}

static u8 *hlsl_to_dxbc_uncached(const char *hlsl, GfxStage st, size_t *len, char *err, size_t errn);

// DXBC kept in the import cache (game "gpu", kind "dxbc"), keyed by the linked HLSL, the stage, the profile and flags, and the
// compiler's identity: D3D12's drivers keep their own compiled pipelines, but the HLSL -> DXBC step (about 5 ms a shader) is ours.
// $SM_GFX_DXBC_CACHE=0: always compiled.
static u8 *hlsl_to_dxbc(const char *hlsl, GfxStage st, size_t *len, char *err, size_t errn)
{
    const char *off = SDL_getenv("SM_GFX_DXBC_CACHE");
    const u64 cid = off && off[0] == '0' ? 0 : (d3dcompile_fn(), d3dcompiler_id());
    if (!cid) return hlsl_to_dxbc_uncached(hlsl, st, len, err, errn);
    u64 key = sm_hash64(hlsl, strlen(hlsl), cid);
    key = sm_cache_mix(key, ((u64)(st == GFX_STAGE_VERTEX ? 1 : 2) << 32) | D3DCOMPILE_OPTIMIZATION_LEVEL1);
    char item[48];
    snprintf(item, sizeof item, "%016llx.%s", (unsigned long long)key, st == GFX_STAGE_VERTEX ? "vs" : "fs");
    SmCacheKey k = { 0 };
    k.game = "gpu", k.kind = "dxbc", k.item = item, k.source = key, k.version = 1;
    u8 *b = NULL;
    size_t n = 0;
    if (sm_cache_get(&k, &b, &n) && n > 0) {
        *len = n;
        return b;
    }
    free(b);
    u8 *res = hlsl_to_dxbc_uncached(hlsl, st, len, err, errn);
    if (res) sm_cache_put(&k, res, *len);
    return res;
}

static u8 *hlsl_to_dxbc_uncached(const char *hlsl, GfxStage st, size_t *len, char *err, size_t errn)
{
    D3DCompileFn fn = d3dcompile_fn();
    if (!fn) {
        snprintf(err, errn, "d3dcompiler_47.dll not available");
        return NULL;
    }
    ID3DBlob *code = NULL, *msgs = NULL;
    HRESULT hr = fn(hlsl, strlen(hlsl), NULL, NULL, NULL, "main", st == GFX_STAGE_VERTEX ? "vs_5_1" : "ps_5_1",
                    D3DCOMPILE_OPTIMIZATION_LEVEL1, 0, &code, &msgs);
    u8 *res = NULL;
    if (SUCCEEDED(hr) && code) {
        *len = ID3D10Blob_GetBufferSize(code);
        res = malloc(*len);
        if (res) memcpy(res, ID3D10Blob_GetBufferPointer(code), *len);
    } else {
        set_err(err, errn, "D3DCompile", msgs ? (const char *)ID3D10Blob_GetBufferPointer(msgs) : "failed", NULL);
    }
    if (code) ID3D10Blob_Release(code);
    if (msgs) ID3D10Blob_Release(msgs);
    return res;
}
#endif

// ---- the disk cache ----------------------------------------------------------------------------------

static u64 program_key(const GfxShaderDesc *d, bool opt)
{
    glslang_version_t gv;
    glslang_get_version(&gv);
    unsigned sx[3];
    spvc_get_version(&sx[0], &sx[1], &sx[2]);
    u64 h = sm_hash64(d->source, strlen(d->source), 0x6766785F73686472ull);
    if (d->defines) h = sm_hash64(d->defines, strlen(d->defines), h);
    h = sm_cache_mix(h, ((u64)GFX_DIALECT_VERSION << 32) | GFX_SHADER_VERSION);
    h = sm_cache_mix(h, opt ? 1 : 0);
    h = sm_cache_mix(h, ((u64)gv.major << 40) | ((u64)gv.minor << 20) | (u64)gv.patch);
    h = sm_cache_mix(h, ((u64)sx[0] << 40) | ((u64)sx[1] << 20) | sx[2]);
    return h;
}

u64 gfx_shader_chain_version(void)
{
    GfxShaderDesc d = { "", NULL, NULL, GFX_OPT_DEFAULT };
    return program_key(&d, gfx_shader_optimize_default());
}

static void cache_key(SmCacheKey *k, char *item, size_t n, u64 key, GfxStage st, bool opt)
{
    snprintf(item, n, "%016llx.%s.%c", (unsigned long long)key, st == GFX_STAGE_VERTEX ? "vs" : "fs", opt ? 'o' : 'u');
    k->game = "gpu";
    k->kind = "spv";
    k->item = item;
    k->source = key;
    k->version = 1;
}

static void put_info(SmWriter *w, const GfxStageInfo *i)
{
    sm_put_u32(w, i->num_samplers);
    sm_put_u32(w, i->num_uniform_buffers);
    sm_put_u32(w, i->uniform_size);
    sm_put_u32(w, i->nsamplers);
    for (u32 k = 0; k < i->nsamplers; k++) {
        sm_put_str(w, i->samplers[k].name);
        sm_put_u32(w, i->samplers[k].binding);
        sm_put_u8(w, i->samplers[k].used);
    }
    sm_put_u32(w, i->nuniforms);
    for (u32 k = 0; k < i->nuniforms; k++) {
        sm_put_str(w, i->uniforms[k].name);
        sm_put_u32(w, i->uniforms[k].offset);
        sm_put_u32(w, i->uniforms[k].size);
    }
}

static void get_name(SmReader *r, char *dst)
{
    char *s = sm_get_str(r);
    snprintf(dst, GFX_SHADER_NAME, "%s", s ? s : "");
    free(s);
}

static bool get_info(SmReader *r, GfxStageInfo *i)
{
    memset(i, 0, sizeof *i);
    i->num_samplers = sm_get_u32(r);
    i->num_uniform_buffers = sm_get_u32(r);
    i->uniform_size = sm_get_u32(r);
    u32 ns = sm_get_u32(r);
    if (ns > GFX_SHADER_MAX_SAMPLERS) return false;
    for (u32 k = 0; k < ns && !r->bad; k++) {
        get_name(r, i->samplers[k].name);
        i->samplers[k].binding = sm_get_u32(r);
        i->samplers[k].used = sm_get_u8(r) != 0;
    }
    i->nsamplers = ns;
    u32 nu = sm_get_u32(r);
    if (nu > GFX_SHADER_MAX_UNIFORMS) return false;
    for (u32 k = 0; k < nu && !r->bad; k++) {
        get_name(r, i->uniforms[k].name);
        i->uniforms[k].offset = sm_get_u32(r);
        i->uniforms[k].size = sm_get_u32(r);
    }
    i->nuniforms = nu;
    return !r->bad;
}

static bool cache_load(u64 key, GfxStage st, bool opt, u32 **words, size_t *nwords, GfxStageInfo *info)
{
    SmCacheKey k;
    char item[40];
    cache_key(&k, item, sizeof item, key, st, opt);
    u8 *bytes;
    size_t len;
    if (!sm_cache_get(&k, &bytes, &len)) return false;
    SmReader r = { bytes, len, 0, false };
    bool ok = false;
    if (sm_get_u32(&r) == CACHE_PAYLOAD_MAGIC) {
        u32 n = sm_get_u32(&r);
        if (n && n < (1u << 24) && r.pos + (size_t)n * 4 <= r.len) {
            u32 *w = malloc((size_t)n * 4);
            if (w) {
                sm_get_bytes(&r, w, (size_t)n * 4);
                if (get_info(&r, info)) *words = w, *nwords = n, ok = true;
                else free(w);
            }
        }
    }
    free(bytes);
    return ok;
}

static void cache_store(u64 key, GfxStage st, bool opt, const u32 *words, size_t nwords, const GfxStageInfo *info)
{
    SmCacheKey k;
    char item[40];
    cache_key(&k, item, sizeof item, key, st, opt);
    SmWriter w = { 0 };
    sm_put_u32(&w, CACHE_PAYLOAD_MAGIC);
    sm_put_u32(&w, (u32)nwords);
    sm_put_bytes(&w, words, nwords * 4);
    put_info(&w, info);
    sm_cache_put(&k, w.buf, w.len);
    free(w.buf);
}

// ---- one program -------------------------------------------------------------------------------------

typedef struct StageCode {
    u32 *spv;
    size_t nwords;
    GfxStageInfo info;
    bool hit;
} StageCode;

static bool compile_stage(const GfxShaderDesc *d, GfxStage st, bool opt, u64 key, StageCode *out, char *err, size_t errn)
{
    memset(out, 0, sizeof *out);
    if (cache_load(key, st, opt, &out->spv, &out->nwords, &out->info)) {
        out->hit = true;
        return true;
    }
    GfxDialectInfo vsi, dia;
    memset(&vsi, 0, sizeof vsi);
    if (st == GFX_STAGE_FRAGMENT && !glsl_front(d, GFX_STAGE_VERTEX, NULL, &vsi, false, NULL, NULL, err, errn)) return false;
    u32 *w = NULL;
    size_t n = 0;
    if (!glsl_front(d, st, st == GFX_STAGE_FRAGMENT ? &vsi : NULL, &dia, true, &w, &n, err, errn)) return false;
    if (!reflect(w, n, &out->info, err, errn)) {
        free(w);
        return false;
    }
    if (opt) {
        size_t on = 0;
        u32 *o = gfx_spirv_optimize(w, n, &on);
        if (o) {
            GfxStageInfo oi;
            if (reflect(o, on, &oi, err, errn)) {
                mark_used_from(&out->info, &oi);
                free(w);
                w = o, n = on;
            } else {
                free(o);
            }
        }
    }
    out->spv = w;
    out->nwords = n;
    cache_store(key, st, opt, w, n, &out->info);
    return true;
}

// vs_hlsl: the D3D12 route keeps the vertex stage's HLSL there (the caller frees it) for the fragment stage's hlsl_link.
static SDL_GPUShader *make_shader(SDL_GPUDevice *dev, GfxStage st, const StageCode *c, char **vs_hlsl, const char *what, f64 *msl_ms, char *err,
                                  size_t errn)
{
    if (gfx_gpu_is_lost()) {   // (a lost device makes nothing more: gfx_gpu.h)
        snprintf(err, errn, "the GPU device is lost");
        return NULL;
    }
    SDL_GPUShaderCreateInfo ci;
    SDL_zero(ci);
    ci.stage = st == GFX_STAGE_VERTEX ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
    ci.num_samplers = c->info.num_samplers;
    ci.num_uniform_buffers = c->info.num_uniform_buffers;
    SDL_GPUShaderFormat have = SDL_GetGPUShaderFormats(dev);
    char *msl = NULL;
    if (have & SDL_GPU_SHADERFORMAT_MSL) {
        f64 t0 = now_ms();
        msl = spirv_to_msl(c->spv, c->nwords, err, errn);
        *msl_ms += now_ms() - t0;
        if (!msl) return NULL;
        const char *dump = SDL_getenv("SM_GFX_DUMP_DIR");   // (debugging: the MSL of every shader made, <what>.vs.msl / .fs.msl)
        if (dump && dump[0]) {
            char path[512];
            snprintf(path, sizeof path, "%s/%s.%s.msl", dump, what, st == GFX_STAGE_VERTEX ? "vs" : "fs");
            SDL_SaveFile(path, msl, strlen(msl));
        }
        const char *hdump = SDL_getenv("SM_GFX_DUMP_HLSL");   // (debugging off Windows: the HLSL the D3D12 route would compile, linked)
        if (hdump && hdump[0]) {
            char herr[256] = "";
            char *h = spirv_to_hlsl(c->spv, c->nwords, herr, sizeof herr);
            if (h && st == GFX_STAGE_FRAGMENT && *vs_hlsl) {
                char *linked = hlsl_link(*vs_hlsl, h);
                if (linked) free(h), h = linked;
            }
            if (h) {
                char path[512];
                snprintf(path, sizeof path, "%s/%s.%s.hlsl", hdump, what, st == GFX_STAGE_VERTEX ? "vs" : "fs");
                SDL_SaveFile(path, h, strlen(h));
            }
            if (st == GFX_STAGE_VERTEX) free(*vs_hlsl), *vs_hlsl = h;
            else free(h);
        }
        const char *nonce = SDL_getenv("SM_GFX_MSL_NONCE");   // (benchmarks: Metal caches by source text; a new comment is a cold compile)
        if (nonce && nonce[0]) {
            size_t nn = strlen(msl) + strlen(nonce) + 16;
            char *m2 = malloc(nn);
            if (m2) {
                snprintf(m2, nn, "// nonce %s\n%s", nonce, msl);
                free(msl);
                msl = m2;
            }
        }
        ci.code = (const Uint8 *)msl;
        ci.code_size = strlen(msl) + 1;
        ci.entrypoint = "main0";   // (SPIRV-Cross renames main)
        ci.format = SDL_GPU_SHADERFORMAT_MSL;
    } else if (have & SDL_GPU_SHADERFORMAT_SPIRV) {
        ci.code = (const Uint8 *)c->spv;   // Vulkan takes the SPIR-V as is (sets 0..3 are SDL_GPU's)
        ci.code_size = c->nwords * 4;
        ci.entrypoint = "main";
        ci.format = SDL_GPU_SHADERFORMAT_SPIRV;
#ifdef _WIN32
    } else if (have & SDL_GPU_SHADERFORMAT_DXBC) {
        // D3D12: SPIR-V -> HLSL -> DXBC (msl_ms counts the translation and the system compiler both: the step before the driver's)
        f64 t0 = now_ms();
        char *hlsl = spirv_to_hlsl(c->spv, c->nwords, err, errn);
        if (hlsl && st == GFX_STAGE_FRAGMENT && *vs_hlsl) {
            char *linked = hlsl_link(*vs_hlsl, hlsl);
            if (linked) free(hlsl), hlsl = linked;
        }
        size_t len = 0;
        u8 *dxbc = hlsl ? hlsl_to_dxbc(hlsl, st, &len, err, errn) : NULL;
        *msl_ms += now_ms() - t0;
        const char *dump = SDL_getenv("SM_GFX_DUMP_DIR");   // (debugging: <what>.vs.hlsl / .fs.hlsl)
        if (hlsl && dump && dump[0]) {
            char path[512];
            snprintf(path, sizeof path, "%s/%s.%s.hlsl", dump, what, st == GFX_STAGE_VERTEX ? "vs" : "fs");
            SDL_SaveFile(path, hlsl, strlen(hlsl));
        }
        if (st == GFX_STAGE_VERTEX) free(*vs_hlsl), *vs_hlsl = hlsl;
        else free(hlsl);
        if (!dxbc) return NULL;
        msl = (char *)dxbc;   // (freed below)
        ci.code = dxbc;
        ci.code_size = len;
        ci.entrypoint = "main";
        ci.format = SDL_GPU_SHADERFORMAT_DXBC;
#endif
    } else {
        snprintf(err, errn, "no shader route to this device's formats (0x%x)", (unsigned)have);
        return NULL;
    }
    (void)vs_hlsl;
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &ci);
    if (!s) set_err(err, errn, "SDL_CreateGPUShader", SDL_GetError(), NULL), gfx_gpu_note_failure(what);
    free(msl);
    return s;
}

bool gfx_shader_compile(SDL_GPUDevice *dev, const GfxShaderDesc *d, GfxProgram **out)
{
    char err[700] = "";
    const char *what = d->what ? d->what : "shader";
    bool opt = d->opt == GFX_OPT_DEFAULT ? gfx_shader_optimize_default() : d->opt == GFX_OPT_ON;
    GfxProgram *p = calloc(1, sizeof *p);
    if (!p) return false;
    SDL_SetAtomicInt(&p->refs, 1);
    snprintf(p->what, sizeof p->what, "%s", what);
    p->optimized = opt;
    p->key = program_key(d, opt);
    StageCode code[GFX_STAGE_COUNT];
    memset(code, 0, sizeof code);
    bool ok = true;
    f64 t0 = now_ms();
    for (int s = 0; s < GFX_STAGE_COUNT && ok; s++) {
        ok = compile_stage(d, (GfxStage)s, opt, p->key, &code[s], err, sizeof err);
        if (ok && code[s].info.uniform_size > MAX_UNIFORM_PUSH) {
            snprintf(err, sizeof err, "uniform block of %u bytes exceeds SDL's push limit of %u", code[s].info.uniform_size, MAX_UNIFORM_PUSH);
            ok = false;
        }
    }
    p->front_ms = now_ms() - t0;
    char *vs_hlsl = NULL;
    for (int s = 0; s < GFX_STAGE_COUNT && ok; s++) {
        f64 t1 = now_ms(), msl0 = p->msl_ms;
        p->shader[s] = make_shader(dev, (GfxStage)s, &code[s], &vs_hlsl, what, &p->msl_ms, err, sizeof err);
        p->create_ms += now_ms() - t1 - (p->msl_ms - msl0);
        p->info[s] = code[s].info;
        p->cache_hit[s] = code[s].hit;
        ok = p->shader[s] != NULL;
    }
    for (int s = 0; s < GFX_STAGE_COUNT; s++) free(code[s].spv);
    free(vs_hlsl);
    if (!ok) {
        if (!gfx_gpu_is_lost()) SDL_Log("gfx: shader '%s' failed: %s", what, err);
        gfx_program_destroy(dev, p);
        return false;
    }
    *out = p;
    return true;
}

void gfx_program_retain(const GfxProgram *p)
{
    if (p) SDL_AddAtomicInt(&((GfxProgram *)p)->refs, 1);
}

// The last hold frees: a pipeline build queued on a worker (gfx_pipeline.c get_q) keeps the program's shaders, so an owner destroying it
// meanwhile (a backdrop on a theme change) doesn't free the Metal functions under the build.
void gfx_program_destroy(SDL_GPUDevice *dev, GfxProgram *p)
{
    if (!p || SDL_AddAtomicInt(&p->refs, -1) > 1) return;
    for (int s = 0; s < GFX_STAGE_COUNT; s++)
        if (p->shader[s]) SDL_ReleaseGPUShader(dev, p->shader[s]);
    free(p);
}

int gfx_program_sampler(const GfxProgram *p, GfxStage s, const char *name)
{
    for (u32 i = 0; i < p->info[s].nsamplers; i++)
        if (p->info[s].samplers[i].used && !strcmp(p->info[s].samplers[i].name, name)) return (int)p->info[s].samplers[i].binding;
    return -1;
}

const GfxUniformMember *gfx_program_uniform(const GfxProgram *p, GfxStage s, const char *name)
{
    for (u32 i = 0; i < p->info[s].nuniforms; i++)
        if (!strcmp(p->info[s].uniforms[i].name, name)) return &p->info[s].uniforms[i];
    return NULL;
}

// ---- async -------------------------------------------------------------------------------------------

struct GfxShaderJob {
    SDL_GPUDevice *dev;
    GfxShaderDesc d;   // strings owned by the job
    SDL_AtomicInt state;   // 0 pending, 1 done, -1 failed
    GfxProgram *result;
};

static void job_run(void *arg)
{
    GfxShaderJob *j = arg;
    GfxProgram *p = NULL;
    bool ok = gfx_shader_compile(j->dev, &j->d, &p);
    j->result = p;
    SDL_SetAtomicInt(&j->state, ok ? 1 : -1);   // (publishes result)
}

GfxShaderJob *gfx_shader_compile_async(SDL_GPUDevice *dev, const GfxShaderDesc *d)
{
    GfxShaderJob *j = calloc(1, sizeof *j);
    if (!j) return NULL;
    j->dev = dev;
    j->d = *d;
    j->d.source = strdup(d->source);
    j->d.defines = d->defines ? strdup(d->defines) : NULL;
    j->d.what = strdup(d->what ? d->what : "shader");
    gfx_work_submit(job_run, j);
    return j;
}

int gfx_shader_job_poll(GfxShaderJob *j, GfxProgram **out)
{
    int s = SDL_GetAtomicInt(&j->state);
    if (!s) return 0;
    *out = j->result;
    free((void *)j->d.source);
    free((void *)j->d.defines);
    free((void *)j->d.what);
    free(j);
    return s;
}
#endif
