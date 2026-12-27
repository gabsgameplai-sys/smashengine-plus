// gfx_pipeline.c — GfxState -> SDL_GPU pipelines and the registry (gfx_pipeline.h).
#ifdef SM_GPU
#include "gfx_pipeline.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gpu.h"
#include "sm_assets.h"

// ---- name mapping ------------------------------------------------------------------------------------
// (the GL enums' numbers, so this file needs no GL header)

GfxBlendFactor gfx_blend_factor_from_gl(u32 e)
{
    switch (e) {
    case 0: return GFX_BF_ZERO;
    case 1: return GFX_BF_ONE;
    case 0x0300: return GFX_BF_SRC_COLOR;
    case 0x0301: return GFX_BF_ONE_MINUS_SRC_COLOR;
    case 0x0302: return GFX_BF_SRC_ALPHA;
    case 0x0303: return GFX_BF_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return GFX_BF_DST_ALPHA;
    case 0x0305: return GFX_BF_ONE_MINUS_DST_ALPHA;
    case 0x0306: return GFX_BF_DST_COLOR;
    case 0x0307: return GFX_BF_ONE_MINUS_DST_COLOR;
    case 0x0308: return GFX_BF_SRC_ALPHA_SATURATE;
    case 0x8001: case 0x8003: return GFX_BF_CONSTANT_COLOR;   // (CONSTANT_ALPHA: SDL_GPU has one blend constant, a colour)
    case 0x8002: case 0x8004: return GFX_BF_ONE_MINUS_CONSTANT_COLOR;
    default: SDL_Log("gfx: unknown GL blend factor 0x%x; using ONE", (unsigned)e); return GFX_BF_ONE;
    }
}

GfxBlendOp gfx_blend_op_from_gl(u32 e)
{
    switch (e) {
    case 0x800A: return GFX_BO_SUBTRACT;
    case 0x800B: return GFX_BO_REVERSE_SUBTRACT;
    case 0x8007: return GFX_BO_MIN;
    case 0x8008: return GFX_BO_MAX;
    default: return GFX_BO_ADD;   // GL_FUNC_ADD 0x8006
    }
}

GfxCompare gfx_compare_from_gl(u32 e)
{
    switch (e) {
    case 0x0200: return GFX_CMP_NEVER;
    case 0x0201: return GFX_CMP_LESS;
    case 0x0202: return GFX_CMP_EQUAL;
    case 0x0203: return GFX_CMP_LEQUAL;
    case 0x0204: return GFX_CMP_GREATER;
    case 0x0205: return GFX_CMP_NOTEQUAL;
    case 0x0206: return GFX_CMP_GEQUAL;
    default: return GFX_CMP_ALWAYS;
    }
}

GfxBlendFactor gfx_blend_factor_from_gx(u32 f, bool is_src)
{
    switch (f) {
    case 0: return GFX_BF_ZERO;
    case 1: return GFX_BF_ONE;
    case 2: return is_src ? GFX_BF_DST_COLOR : GFX_BF_SRC_COLOR;
    case 3: return is_src ? GFX_BF_ONE_MINUS_DST_COLOR : GFX_BF_ONE_MINUS_SRC_COLOR;
    case 4: return GFX_BF_SRC_ALPHA;
    case 5: return GFX_BF_ONE_MINUS_SRC_ALPHA;
    case 6: return GFX_BF_DST_ALPHA;
    default: return GFX_BF_ONE_MINUS_DST_ALPHA;
    }
}

GfxState gfx_state_default(SDL_GPUTextureFormat color_format)
{
    GfxState s;
    memset(&s, 0, sizeof s);
    s.depth_func = GFX_CMP_LESS;
    s.src_color = s.src_alpha = GFX_BF_ONE;
    s.dst_color = s.dst_alpha = GFX_BF_ZERO;
    s.color_format = color_format;
    s.depth_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    return s;
}

static SDL_GPUBlendFactor sdl_factor(GfxBlendFactor f)
{
    static const SDL_GPUBlendFactor m[] = {
        SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
        SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
        SDL_GPU_BLENDFACTOR_CONSTANT_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR, SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE,
    };
    return m[f];
}

static SDL_GPUBlendOp sdl_blend_op(GfxBlendOp o)
{
    static const SDL_GPUBlendOp m[] = { SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_REVERSE_SUBTRACT,
                                        SDL_GPU_BLENDOP_MIN, SDL_GPU_BLENDOP_MAX };
    return m[o];
}

static SDL_GPUCompareOp sdl_compare(GfxCompare c)
{
    static const SDL_GPUCompareOp m[] = { SDL_GPU_COMPAREOP_NEVER,   SDL_GPU_COMPAREOP_LESS,    SDL_GPU_COMPAREOP_EQUAL,
                                          SDL_GPU_COMPAREOP_LESS_OR_EQUAL, SDL_GPU_COMPAREOP_GREATER, SDL_GPU_COMPAREOP_NOT_EQUAL,
                                          SDL_GPU_COMPAREOP_GREATER_OR_EQUAL, SDL_GPU_COMPAREOP_ALWAYS };
    return m[c];
}

// ---- building one -------------------------------------------------------------------------------------

static SDL_GPUGraphicsPipeline *build(SDL_GPUDevice *dev, SDL_GPUShader *vs, SDL_GPUShader *fs, const GfxVertexLayout *lay,
                                      const GfxState *st, const char *what)
{
    if (gfx_gpu_is_lost()) return NULL;   // (a lost device makes nothing more: gfx_gpu.h)
    SDL_GPUVertexBufferDescription vb[GFX_MAX_VERTEX_BUFFERS];
    SDL_GPUVertexAttribute va[GFX_MAX_VERTEX_ATTRS];
    SDL_zeroa(vb);
    SDL_zeroa(va);
    u32 nb = lay ? lay->nbuffers : 0, na = lay ? lay->nattrs : 0;
    for (u32 i = 0; i < nb; i++) {
        vb[i].slot = i;
        vb[i].pitch = lay->buffer[i].pitch;
        vb[i].input_rate = lay->buffer[i].instanced ? SDL_GPU_VERTEXINPUTRATE_INSTANCE : SDL_GPU_VERTEXINPUTRATE_VERTEX;
    }
    for (u32 i = 0; i < na; i++) {
        va[i].location = lay->attr[i].location;
        va[i].buffer_slot = lay->attr[i].buffer;
        va[i].format = lay->attr[i].format;
        va[i].offset = lay->attr[i].offset;
    }
    SDL_GPUColorTargetDescription ct;
    SDL_zero(ct);
    ct.format = st->color_format;
    ct.blend_state.enable_blend = st->blend;
    ct.blend_state.src_color_blendfactor = sdl_factor(st->src_color);
    ct.blend_state.dst_color_blendfactor = sdl_factor(st->dst_color);
    ct.blend_state.src_alpha_blendfactor = sdl_factor(st->src_alpha);
    ct.blend_state.dst_alpha_blendfactor = sdl_factor(st->dst_alpha);
    ct.blend_state.color_blend_op = sdl_blend_op(st->color_op);
    ct.blend_state.alpha_blend_op = sdl_blend_op(st->alpha_op);
    if (st->color_mask && st->color_mask != 0xF) {
        ct.blend_state.enable_color_write_mask = true;
        ct.blend_state.color_write_mask = (SDL_GPUColorComponentFlags)((st->color_mask & 1 ? SDL_GPU_COLORCOMPONENT_R : 0) |
                                                                       (st->color_mask & 2 ? SDL_GPU_COLORCOMPONENT_G : 0) |
                                                                       (st->color_mask & 4 ? SDL_GPU_COLORCOMPONENT_B : 0) |
                                                                       (st->color_mask & 8 ? SDL_GPU_COLORCOMPONENT_A : 0));
    }
    SDL_GPUGraphicsPipelineCreateInfo ci;
    SDL_zero(ci);
    ci.vertex_shader = vs;
    ci.fragment_shader = fs;
    ci.vertex_input_state.vertex_buffer_descriptions = vb;
    ci.vertex_input_state.num_vertex_buffers = nb;
    ci.vertex_input_state.vertex_attributes = va;
    ci.vertex_input_state.num_vertex_attributes = na;
    static const SDL_GPUPrimitiveType prim[] = { SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP,
                                                 SDL_GPU_PRIMITIVETYPE_LINELIST, SDL_GPU_PRIMITIVETYPE_LINESTRIP,
                                                 SDL_GPU_PRIMITIVETYPE_POINTLIST };
    ci.primitive_type = prim[st->prim];
    ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    ci.rasterizer_state.cull_mode = st->cull == GFX_CULL_FRONT ? SDL_GPU_CULLMODE_FRONT
                                    : st->cull == GFX_CULL_BACK ? SDL_GPU_CULLMODE_BACK
                                                                : SDL_GPU_CULLMODE_NONE;
    ci.rasterizer_state.front_face = st->front == GFX_FRONT_CW ? SDL_GPU_FRONTFACE_CLOCKWISE : SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    ci.rasterizer_state.enable_depth_bias = st->depth_bias;
    ci.rasterizer_state.depth_bias_constant_factor = st->bias_constant;
    ci.rasterizer_state.depth_bias_slope_factor = st->bias_slope;
    ci.rasterizer_state.depth_bias_clamp = st->bias_clamp;
    ci.rasterizer_state.enable_depth_clip = true;
    ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    ci.depth_stencil_state.enable_depth_test = st->depth_test;
    ci.depth_stencil_state.enable_depth_write = st->depth_write;
    ci.depth_stencil_state.compare_op = sdl_compare(st->depth_func);
    ci.target_info.color_target_descriptions = &ct;
    ci.target_info.num_color_targets = st->color_format != SDL_GPU_TEXTUREFORMAT_INVALID ? 1 : 0;
    ci.target_info.depth_stencil_format = st->depth_format;
    ci.target_info.has_depth_stencil_target = st->depth_format != SDL_GPU_TEXTUREFORMAT_INVALID;
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(dev, &ci);
    if (!p && !gfx_gpu_note_failure(what)) SDL_Log("gfx: pipeline '%s' failed: %s", what, SDL_GetError());
    gfx_gpu_debug_poll(what);
    return p;
}

// ---- the registry ------------------------------------------------------------------------------------

typedef enum { PL_PENDING, PL_READY, PL_FAILED } PlState;

typedef struct PlEntry {
    u64 key;
    PlState state;
    SDL_GPUGraphicsPipeline *pipe;
    char what[64];
} PlEntry;

struct GfxPipelineCache {
    SDL_GPUDevice *dev;
    SDL_Mutex *mu;
    PlEntry **tab;   // open addressing over entry pointers (entries never move: a worker holds one)
    u32 cap, count;
    SDL_AtomicInt pending;
};

GfxPipelineCache *gfx_pipeline_cache_create(SDL_GPUDevice *dev)
{
    GfxPipelineCache *c = SDL_calloc(1, sizeof *c);
    if (!c) return NULL;
    c->dev = dev;
    c->mu = SDL_CreateMutex();
    c->cap = 64;
    c->tab = SDL_calloc(c->cap, sizeof *c->tab);
    return c;
}

void gfx_pipeline_cache_destroy(GfxPipelineCache *c)
{
    if (!c) return;
    while (SDL_GetAtomicInt(&c->pending)) SDL_Delay(1);   // (the workers' builds finish: they hold shaders and entries)
    for (u32 i = 0; i < c->cap; i++) {
        PlEntry *e = c->tab[i];
        if (!e) continue;
        if (e->pipe) SDL_ReleaseGPUGraphicsPipeline(c->dev, e->pipe);
        SDL_free(e);
    }
    SDL_free(c->tab);
    SDL_DestroyMutex(c->mu);
    SDL_free(c);
}

u32 gfx_pipeline_cache_pending(GfxPipelineCache *c) { return (u32)SDL_GetAtomicInt(&c->pending); }

u32 gfx_pipeline_cache_count(GfxPipelineCache *c)
{
    SDL_LockMutex(c->mu);
    u32 n = 0;
    for (u32 i = 0; i < c->cap; i++)
        if (c->tab[i] && c->tab[i]->state == PL_READY) n++;
    SDL_UnlockMutex(c->mu);
    return n;
}

static u64 mix(u64 h, u64 v) { return sm_hash64(&v, sizeof v, h); }

static u64 state_key(u64 prog_key, const GfxVertexLayout *lay, const GfxState *s)
{
    u64 h = mix(0x9E3779B97F4A7C15ull, prog_key);
    if (lay) {
        h = mix(h, lay->nbuffers);
        for (u32 i = 0; i < lay->nbuffers; i++) h = mix(h, ((u64)lay->buffer[i].pitch << 1) | lay->buffer[i].instanced);
        h = mix(h, lay->nattrs);
        for (u32 i = 0; i < lay->nattrs; i++)
            h = mix(mix(h, ((u64)lay->attr[i].location << 32) | ((u64)lay->attr[i].buffer << 16) | (u64)lay->attr[i].format),
                    lay->attr[i].offset);
    }
    u32 fbias, fslope, fclamp;
    memcpy(&fbias, &s->bias_constant, 4), memcpy(&fslope, &s->bias_slope, 4), memcpy(&fclamp, &s->bias_clamp, 4);
    h = mix(h, (u64)s->depth_test | ((u64)s->depth_write << 1) | ((u64)s->blend << 2) | ((u64)s->depth_bias << 3) |
                   ((u64)s->depth_func << 8) | ((u64)s->cull << 12) | ((u64)s->front << 14) | ((u64)s->prim << 16) |
                   ((u64)s->color_mask << 20));
    h = mix(h, (u64)s->src_color | ((u64)s->dst_color << 8) | ((u64)s->src_alpha << 16) | ((u64)s->dst_alpha << 24) |
                   ((u64)s->color_op << 32) | ((u64)s->alpha_op << 40));
    h = mix(h, ((u64)s->color_format << 32) | (u64)s->depth_format);
    h = mix(h, s->depth_bias ? ((u64)fbias << 32) | fslope : 0);
    h = mix(h, s->depth_bias ? fclamp : 0);
    return h;
}

// Find or add the entry for `key` (under the lock). *added: it is new (PENDING).
static PlEntry *find_or_add(GfxPipelineCache *c, u64 key, const char *what, bool *added)
{
    *added = false;
    if (c->count * 2 >= c->cap) {   // grow at half full
        u32 ncap = c->cap * 2;
        PlEntry **nt = SDL_calloc(ncap, sizeof *nt);
        for (u32 i = 0; i < c->cap; i++) {
            if (!c->tab[i]) continue;
            u32 j = (u32)c->tab[i]->key & (ncap - 1);
            while (nt[j]) j = (j + 1) & (ncap - 1);
            nt[j] = c->tab[i];
        }
        SDL_free(c->tab);
        c->tab = nt;
        c->cap = ncap;
    }
    u32 i = (u32)key & (c->cap - 1);
    while (c->tab[i]) {
        if (c->tab[i]->key == key) return c->tab[i];
        i = (i + 1) & (c->cap - 1);
    }
    PlEntry *e = SDL_calloc(1, sizeof *e);
    if (!e) return NULL;
    e->key = key;
    e->state = PL_PENDING;
    snprintf(e->what, sizeof e->what, "%s", what);
    c->tab[i] = e;
    c->count++;
    *added = true;
    return e;
}

static void miss(const char *what, f64 stall_ms)
{
    SDL_Log("gfx: pipeline miss %s", what);
    char buf[96];
    snprintf(buf, sizeof buf, "pipeline miss %s", what);
    gfx_miss_notify(buf, stall_ms);
}

typedef struct BuildJob {
    GfxPipelineCache *c;
    PlEntry *e;
    GfxProgram *prog;   // held (gfx_program_retain) until the build ends
    GfxVertexLayout lay;
    GfxState st;
} BuildJob;

static void finish(GfxPipelineCache *c, PlEntry *e, SDL_GPUGraphicsPipeline *p)
{
    SDL_LockMutex(c->mu);
    e->pipe = p;
    e->state = p ? PL_READY : PL_FAILED;
    SDL_UnlockMutex(c->mu);
}

static void build_job(void *arg)
{
    BuildJob *j = arg;
    SDL_GPUGraphicsPipeline *p = build(j->c->dev, j->prog->shader[GFX_STAGE_VERTEX], j->prog->shader[GFX_STAGE_FRAGMENT], &j->lay, &j->st, j->e->what);
    finish(j->c, j->e, p);
    gfx_program_destroy(j->c->dev, j->prog);   // the job's hold
    SDL_AddAtomicInt(&j->c->pending, -1);
    SDL_free(j);
}

static SDL_GPUGraphicsPipeline *get_q(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st, bool sync, bool quiet)
{
    u64 key = state_key(prog->key, lay, st);
    bool added;
    SDL_LockMutex(c->mu);
    PlEntry *e = find_or_add(c, key, prog->what, &added);
    SDL_GPUGraphicsPipeline *ready = e && e->state == PL_READY ? e->pipe : NULL;
    SDL_UnlockMutex(c->mu);
    if (!e || ready) return ready;
    if (!added) return NULL;   // pending or failed (logged when it failed)
    GfxVertexLayout none;
    memset(&none, 0, sizeof none);
    if (sync) {
        u64 t0 = SDL_GetTicksNS();
        SDL_GPUGraphicsPipeline *p = build(c->dev, prog->shader[GFX_STAGE_VERTEX], prog->shader[GFX_STAGE_FRAGMENT], lay ? lay : &none, st, e->what);
        f64 ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
        finish(c, e, p);
        if (!quiet) miss(e->what, ms);
        return p;
    }
    BuildJob *j = SDL_calloc(1, sizeof *j);
    if (!j) return NULL;
    j->c = c, j->e = e;
    j->prog = (GfxProgram *)prog;
    gfx_program_retain(prog);
    j->lay = lay ? *lay : none;
    j->st = *st;
    SDL_AddAtomicInt(&c->pending, 1);
    if (!quiet) miss(e->what, 0.0);
    gfx_work_submit(build_job, j);
    return NULL;
}

static SDL_GPUGraphicsPipeline *get(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st, bool sync)
{
    return get_q(c, prog, lay, st, sync, false);
}

SDL_GPUGraphicsPipeline *gfx_pipeline_get(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st)
{
    return get(c, prog, lay, st, false);
}

SDL_GPUGraphicsPipeline *gfx_pipeline_get_sync(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st)
{
    SDL_GPUGraphicsPipeline *p = get(c, prog, lay, st, true);
    if (p) return p;
    // another caller's build in flight: wait for it
    u64 key = state_key(prog->key, lay, st);
    for (;;) {
        SDL_LockMutex(c->mu);
        PlEntry *e = NULL;
        for (u32 i = (u32)key & (c->cap - 1); c->tab[i]; i = (i + 1) & (c->cap - 1))
            if (c->tab[i]->key == key) {
                e = c->tab[i];
                break;
            }
        PlState s = e ? e->state : PL_FAILED;
        p = e ? e->pipe : NULL;
        SDL_UnlockMutex(c->mu);
        if (s != PL_PENDING) return p;
        SDL_Delay(1);
    }
}
// ---- phase 4 (mesh_gpu.c) ----
SDL_GPUGraphicsPipeline *gfx_pipeline_prewarm(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st)
{
    return get_q(c, prog, lay, st, false, true);
}

SDL_GPUGraphicsPipeline *gfx_pipeline_prewarm_sync(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st)
{
    SDL_GPUGraphicsPipeline *p = get_q(c, prog, lay, st, true, true);
    return p ? p : gfx_pipeline_get_sync(c, prog, lay, st);   // (another caller's build in flight: wait for it)
}

SDL_GPUGraphicsPipeline *gfx_pipeline_peek(GfxPipelineCache *c, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st)
{
    u64 key = state_key(prog->key, lay, st);
    SDL_GPUGraphicsPipeline *p = NULL;
    SDL_LockMutex(c->mu);
    for (u32 i = (u32)key & (c->cap - 1); c->tab[i]; i = (i + 1) & (c->cap - 1))
        if (c->tab[i]->key == key) {
            p = c->tab[i]->state == PL_READY ? c->tab[i]->pipe : NULL;
            break;
        }
    SDL_UnlockMutex(c->mu);
    return p;
}

bool gfx_pipeline_build_once(SDL_GPUDevice *dev, const GfxProgram *prog, const GfxVertexLayout *lay, const GfxState *st, f64 *ms)
{
    GfxVertexLayout none;
    memset(&none, 0, sizeof none);
    const u64 t0 = SDL_GetTicksNS();
    SDL_GPUGraphicsPipeline *p = build(dev, prog->shader[GFX_STAGE_VERTEX], prog->shader[GFX_STAGE_FRAGMENT], lay ? lay : &none, st, prog->what);
    if (ms) *ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
    if (p) SDL_ReleaseGPUGraphicsPipeline(dev, p);
    return p != NULL;
}
#endif
