// mesh_gpu.c — the model pass, SDL_GPU half (mesh_gl.c is the GL one; docs/sdl_gpu_port.md phase 4). The same GLSL body
// (mesh_glsl_src) and the same generated specialisation header (mesh_spec_header) as GL, compiled by gfx_shader.c: one program per
// material structure on the worker pool (the SPIR-V cached on disk by the key's hash), one pipeline per (program, fixed state, target
// format) through gfx_pipeline.h's registry, and the shared uniform-driven "uber" program (built at init) drawing a material until its
// own pipeline is ready: the GL deferral's semantics with nothing ever compiled on the main thread.
//
//   * uniforms: each program has a std140 block per stage (about 1.1 KB vertex, 1.5 KB fragment), kept per program (as GL keeps a
//     program's uniforms), the view's once per mesh_draw and the material's per draw, pushed whole before each draw.
//   * the bone palette and the recolour table are RGBA32F textures from pools, as GL's; they are written on a command buffer of their own
//     (gfx_gpu_side_upload_texture: legal inside the frame's open render pass, no pass split) and read with texelFetch.
//   * the screen's pass has to carry depth (main.c opens it so; the character select's canvas has it): a pass without depth draws
//     depth-test off with one log line.
//   * targets: a MeshTarget is a GfxTarget drawn through a pushed pass (gfx_gpu_pass_push); its passes are FLIPPED (the vertex stage
//     negates clip y by u_ypol, the pipeline's front face swaps, the fragment derivatives' sign by u_dfdy) so its memory holds what GL's
//     does (row 0 = bottom), whatever samples or reads it back; the screen and the canvas are natural.
//   * viewport / scissor are kept here in GL's terms (origin bottom-left) and re-applied whenever the pass changed (gfx_gpu_pass_serial).
#ifdef SM_GPU
#include "mesh_priv.h"
#include "drawlog.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#include "gfx_pipeline.h"
#include "gfx_shader.h"
#include "skinbuild.h"
#include "sm_cache.h"

#define BONE_ROW 512
#define BONE_CLASSES 6
#define RTAB_W 512
#define MESH_FRAMES_IN_FLIGHT 3
#define POOL_BYTES (32u << 20)
#define TCACHE_SLOTS 2048
#define TCACHE_MAX 1536
#define TCACHE_ARENA (2u << 20)
#define PROG_SLOTS 4096
#define MBLK 4096          // a program's block image per stage (the real blocks are about 1.1 and 1.5 KB)
#define MAX_WANT 16        // states a slot builds ahead

// The names of the uniforms (mesh_gl.c's MESH_ULOCS, plus the two this half adds): looked up in each program's reflected blocks.
#define MESH_ULOCS(X)                                                                                                        \
    X(vp) X(view) X(light_dir) X(light_col) X(ambient) X(flags) X(cc0c) X(cc0a) X(cc1c) X(cc1a) X(prim) X(env)             \
    X(primlod) X(alpha_ref) X(tint) X(has_tex) X(chan) X(amb) X(shin) X(texgen) X(tms) X(tmt) X(nst) X(sc) X(sa) X(so)       \
    X(sk) X(nl) X(lpos) X(ldir) X(lcol) X(la) X(lk) X(sdir) X(scol) X(fog) X(fogp) X(fogc) X(tproj) X(pmap)                  \
    X(pbr) X(rim) X(sss) X(sss2) X(rc) X(rvc) X(cap) X(capo) X(freg) X(wd0) X(wd1) X(wd2) X(shd) X(amode) X(asky) X(agnd) X(fsky) X(fgnd) X(sh)                 \
    X(srim) X(fres) X(glut) X(lkg) X(lkh) X(lkw) X(lon) X(lkl) X(lkr) X(lku) X(lkwr) X(s4) X(s4spec) X(csc) X(s4refl) X(s4rg) X(s4cube) \
    X(ovc) X(ova) X(ovm) X(ovd) X(ovi) X(ovh) X(dcol) X(ypol) X(dfdy) X(iblr) X(skys) X(skyc) X(ufog) X(s4f) X(bkd) X(bkc) X(shm) X(shp) \
    X(clipy) X(inst) X(ninst) X(win) X(vbase) X(shx) X(wtr)
enum {
#define E(n) U_##n,
    MESH_ULOCS(E)
#undef E
        U_COUNT
};
static const char *const kUName[U_COUNT] = {
#define N(n) "u_" #n,
    MESH_ULOCS(N)
#undef N
};

// The textures a program samples, by sampler name.
enum { S_TEX0, S_TEX1, S_TEX2, S_TEX3, S_NTEX, S_PTEX, S_RMAP0, S_RMAP1, S_RMAP2, S_RMAP3, S_BONES, S_RTAB, S_LUT, S_IBL, S_SHADOW, S_WANC, S_SANC, S_WTRD, S_COUNT };
static const char *const kSName[S_COUNT] = { "u_tex0", "u_tex1", "u_tex2", "u_tex3", "u_ntex", "u_ptex", "u_rmap0", "u_rmap1",
                                             "u_rmap2", "u_rmap3", "u_bones", "u_rtab", "u_lut", "u_ibl", "u_shadow", "u_wanc", "u_sanc", "u_wtrd" };

typedef struct MPG {   // a program's blocks and slot tables
    GfxProgram *prog;
    int off[GFX_STAGE_COUNT][U_COUNT];
    int sk[GFX_STAGE_COUNT][GFX_SHADER_MAX_SAMPLERS];   // per sampler slot of the program's table: which S_*, or -1
    u32 view_gen;
    u8 blk[GFX_STAGE_COUNT][MBLK];
} MPG;

// A pipeline state in a fixed, padding-free form: compared, stored in the manifest (below) and turned back into a GfxState.
typedef struct PState {
    u8 depth_test, depth_write, depth_func, cull, front, blend, src_color, dst_color, src_alpha, dst_alpha, color_op, alpha_op, color_mask,
        depth_bias, prim, _pad;
    f32 bias_constant, bias_slope, bias_clamp;
    u32 color_format, depth_format;
} PState;

static PState pack_state(const GfxState *s)
{
    PState p;
    memset(&p, 0, sizeof p);
    p.depth_test = s->depth_test, p.depth_write = s->depth_write, p.depth_func = (u8)s->depth_func, p.cull = (u8)s->cull, p.front = (u8)s->front;
    p.blend = s->blend, p.src_color = (u8)s->src_color, p.dst_color = (u8)s->dst_color, p.src_alpha = (u8)s->src_alpha, p.dst_alpha = (u8)s->dst_alpha;
    p.color_op = (u8)s->color_op, p.alpha_op = (u8)s->alpha_op, p.color_mask = s->color_mask, p.depth_bias = s->depth_bias, p.prim = (u8)s->prim;
    p.bias_constant = s->bias_constant, p.bias_slope = s->bias_slope, p.bias_clamp = s->bias_clamp;
    p.color_format = (u32)s->color_format, p.depth_format = (u32)s->depth_format;
    return p;
}

static GfxState unpack_state(const PState *p)
{
    GfxState s = gfx_state_default((SDL_GPUTextureFormat)p->color_format);
    s.depth_test = p->depth_test, s.depth_write = p->depth_write, s.depth_func = (GfxCompare)p->depth_func, s.cull = (GfxCull)p->cull;
    s.front = (GfxFront)p->front, s.blend = p->blend, s.src_color = (GfxBlendFactor)p->src_color, s.dst_color = (GfxBlendFactor)p->dst_color;
    s.src_alpha = (GfxBlendFactor)p->src_alpha, s.dst_alpha = (GfxBlendFactor)p->dst_alpha, s.color_op = (GfxBlendOp)p->color_op;
    s.alpha_op = (GfxBlendOp)p->alpha_op, s.color_mask = p->color_mask, s.depth_bias = p->depth_bias, s.prim = (GfxPrim)p->prim;
    s.bias_constant = p->bias_constant, s.bias_slope = p->bias_slope, s.bias_clamp = p->bias_clamp;
    s.depth_format = (SDL_GPUTextureFormat)p->depth_format;
    return s;
}

typedef struct PSlot {
    ProgKey key;
    u64 hash;
    bool used;
    u8 state;   // 0 wanted (queued), 1 compiling, 2 ready, 3 failed
    GfxShaderJob *job;
    MPG *mp;
    PState want[MAX_WANT];
    u32 nwant;
    u64 t0;
} PSlot;

typedef struct TexPool {
    SDL_GPUTexture **tex;
    u32 *epoch;
    u32 n, cap, next, max;
    u32 w, h;
} TexPool;
typedef struct TCacheEntry { u64 hash; u32 nf, off; SDL_GPUTexture *tex; u8 kind, used; } TCacheEntry;

struct GpuMesh {
    SDL_GPUBuffer *vb;
    SDL_GPUTexture **tex, **tex_target, **rmap;
    u32 nv;
};

static struct {
    GfxDevice *dev;
    SDL_GPUDevice *sdl;
    GfxPipelineCache *pc;
    GfxVertexLayout lay;
    bool ok;
    MPG *uber;
    GfxProgram *clr, *img, *msk;
    f32 mask[2 * MESH_MASK_MAX];   // mesh_viewport_mask: a convex polygon (framebuffer pixels, origin bottom-left)
    s32 nmask;
    SDL_GPUTexture *white, *white3d, *zero_r8, *none_f, *blank;
    SDL_GPUSampler *smp[2][3][3], *smp_lut;
    struct { u32 key; SDL_GPUSampler *s; } msmp[64];   // the mip-chain samplers (msampler), by key
    u32 nmsmp;
    PSlot *slot;
    u32 *comp;         // slots compiling
    u32 ncomp, ccap;
    u32 nready, nfail, nqueued;
    f64 compile_ms_total, wall_ms_total;
    u32 cache_hits;
    int spec;
    u32 view_gen;
    const MeshView *view;
    TexPool bones_pool[BONE_CLASSES], rtab_pool;
    SDL_GPUTexture *bones_tex;
    u32 epoch;
    TCacheEntry *tcache;
    u32 tcache_n, arena_used;
    f32 *arena;
    f32 bones[RM_MAX_BONES * 12];
    MeshOverlay ovl;
    // pass state in GL's terms
    bool vp_valid, sc_on;
    s32 vp[4], sc[4];
    u32 applied_serial;
    bool dirty;
    bool flip;
    struct { bool vp_valid, sc_on; s32 vp[4], sc[4]; bool flip; } sv[4];   // (target_begin's saved states: targets nest, a shadow map drawn inside an offscreen scene)
    u32 nsv;
    bool warned_nopass, warned_nodepth, warned_cullboth;
    u32 nmiss_draws, nskipped;
    u32 draw_calls, draws;   // per-frame counters
    s32 win_base;            // mesh_set_wire_in: the call's anchor base, gl_VertexID / 3 + this a triangle's number (WIN_NONE: none)
    // the manifest: the states a material's pipelines were wanted in (late ones recorded), kept in the cache for the next run
    struct ManEnt { u64 hash; PState st; } *man;
    u32 nman, cman;
    bool man_dirty;
    u32 frames;
    u32 nlate;
    u64 cpu_ns, cpu_ns_total;   // time in mesh_gpu_draw (this report period)
    u32 nside, nside_total, ndraw_total, ncall_total, nstats;
} G;

// ---------------------------------------------------------------------------------------------------------------------------
// programs

static bool spec_on(void)
{
    if (G.spec < 0) {
        const char *e = SDL_getenv("SM_MESH_UBER");
        G.spec = e && *e && strcmp(e, "0") ? 0 : 1;
    }
    return G.spec == 1;
}

static MPG *mpg_make(GfxProgram *p)
{
    MPG *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->prog = p;
    for (int s = 0; s < GFX_STAGE_COUNT; s++) {
        if (p->info[s].uniform_size > MBLK) {
            SDL_Log("mesh: program '%s' stage %d block is %u bytes (> %u)", p->what, s, p->info[s].uniform_size, MBLK);
            free(m);
            return NULL;
        }
        for (int u = 0; u < U_COUNT; u++) {
            const GfxUniformMember *mm = gfx_program_uniform(p, (GfxStage)s, kUName[u]);
            m->off[s][u] = mm ? (int)mm->offset : -1;
        }
        for (u32 i = 0; i < GFX_SHADER_MAX_SAMPLERS; i++) m->sk[s][i] = -1;
        for (u32 i = 0; i < p->info[s].nsamplers; i++)
            for (int k = 0; k < S_COUNT; k++)
                if (!strcmp(p->info[s].samplers[i].name, kSName[k])) m->sk[s][i] = k;
    }
    return m;
}

static void put(MPG *m, int id, const void *d, u32 n)
{
    for (int s = 0; s < GFX_STAGE_COUNT; s++) {
        int o = m->off[s][id];
        if (o >= 0 && o + n <= MBLK) memcpy(m->blk[s] + o, d, n);
    }
}
static void put_i(MPG *m, int id, s32 v) { put(m, id, &v, 4); }
static void put_f(MPG *m, int id, f32 v) { put(m, id, &v, 4); }
static void put_arr3(MPG *m, int id, const f32 *d, u32 n)   // vec3[n]: 16-byte stride in std140
{
    for (int s = 0; s < GFX_STAGE_COUNT; s++) {
        int o = m->off[s][id];
        for (u32 i = 0; o >= 0 && i < n && (u32)o + 16 * i + 12 <= MBLK; i++) memcpy(m->blk[s] + o + 16 * i, d + 3 * i, 12);
    }
}

static void mpg_free(MPG *m)
{
    if (!m) return;
    if (m->prog) gfx_program_destroy(G.sdl, m->prog);
    free(m);
}


// ---- the manifest: (material key, pipeline state) pairs a run needed beyond what its models' draws predicted (a flipped target's states, a
// faded shadow's, the animated materials'). Read at start, so the next run builds those with the rest at its loading screen: a warm launch
// meets no late pipeline. One small file in the import cache (game "gpu", kind "meshstates").
#define MAN_MAGIC 0x31534D4Du   // "MMS1"
static void man_key(SmCacheKey *k)
{
    k->game = "gpu", k->kind = "meshstates", k->item = "all";
    k->source = sm_cache_mix(sizeof(PState) | ((u64)sizeof(ProgKey) << 16), GFX_SHADER_VERSION);
    k->version = 1;
}

static void man_load(void)
{
    SmCacheKey k;
    man_key(&k);
    u8 *b;
    size_t n;
    if (!sm_cache_get(&k, &b, &n)) return;
    SmReader r = { b, n, 0, false };
    if (sm_get_u32(&r) == MAN_MAGIC) {
        u32 cnt = sm_get_u32(&r);
        if (cnt < (1u << 20) && r.pos + (size_t)cnt * (8 + sizeof(PState)) <= r.len) {
            G.man = malloc(sizeof *G.man * (cnt ? cnt : 1));
            for (u32 i = 0; G.man && i < cnt; i++) {
                sm_get_bytes(&r, &G.man[i].hash, 8);
                sm_get_bytes(&r, &G.man[i].st, sizeof(PState));
            }
            G.nman = G.cman = G.man ? cnt : 0;
        }
    }
    free(b);
}

static void man_save(void)
{
    if (!G.man_dirty) return;
    G.man_dirty = false;
    SmCacheKey k;
    man_key(&k);
    SmWriter w = { 0 };
    sm_put_u32(&w, MAN_MAGIC);
    sm_put_u32(&w, G.nman);
    for (u32 i = 0; i < G.nman; i++) sm_put_bytes(&w, &G.man[i].hash, 8), sm_put_bytes(&w, &G.man[i].st, sizeof(PState));
    sm_cache_put(&k, w.buf, w.len);
    free(w.buf);
}

static void man_add(u64 hash, const PState *st)
{
    for (u32 i = 0; i < G.nman; i++)
        if (G.man[i].hash == hash && !memcmp(&G.man[i].st, st, sizeof *st)) return;
    if (G.nman == G.cman) {
        G.cman = G.cman ? G.cman * 2 : 256;
        G.man = realloc(G.man, sizeof *G.man * G.cman);
    }
    G.man[G.nman].hash = hash, G.man[G.nman].st = *st;
    G.nman++;
    G.man_dirty = true;
}

static PSlot *slot_find(const ProgKey *k, u64 h)
{
    if (!G.slot) G.slot = calloc(PROG_SLOTS, sizeof *G.slot);
    if (!G.slot) return NULL;
    for (u32 i = 0; i < PROG_SLOTS; i++) {
        u32 j = (u32)(h + i) & (PROG_SLOTS - 1);
        if (!G.slot[j].used || (G.slot[j].hash == h && !memcmp(&G.slot[j].key, k, sizeof *k))) return &G.slot[j];
    }
    return NULL;
}

static void slot_start(PSlot *sl)
{
    char *hdr = mesh_spec_header(&sl->key);
    if (!hdr) {
        sl->state = 3, G.nfail++;
        return;
    }
    char *def = malloc(strlen(hdr) + 64);
    snprintf(def, strlen(hdr) + 64, "#define SM_GL_CLIP 1\n%s", hdr);
    free(hdr);
    char what[GFX_SHADER_NAME];
    snprintf(what, sizeof what, "mesh %08x", (u32)sl->hash);
    GfxShaderDesc d = { mesh_glsl_src(), def, what, GFX_OPT_DEFAULT };
    sl->job = gfx_shader_compile_async(G.sdl, &d);
    free(def);
    sl->t0 = SDL_GetTicksNS();
    if (!sl->job) {
        sl->state = 3, G.nfail++;
        return;
    }
    sl->state = 1;
    if (G.ncomp == G.ccap) {
        G.ccap = G.ccap ? G.ccap * 2 : 64;
        G.comp = realloc(G.comp, sizeof *G.comp * G.ccap);
    }
    G.comp[G.ncomp++] = (u32)(sl - G.slot);
}

static PSlot *prog_want(const ProgKey *k)
{
    u64 h = mesh_prog_hash(k);
    PSlot *sl = slot_find(k, h);
    if (sl && !sl->used) {
        sl->key = *k, sl->hash = h, sl->used = true;
        G.nqueued++;
        for (u32 i = 0; i < G.nman; i++)   // (what an earlier run needed of this material)
            if (G.man[i].hash == h && sl->nwant < MAX_WANT) {
                sl->want[sl->nwant++] = G.man[i].st;
                GfxState st = unpack_state(&G.man[i].st);
                gfx_pipeline_prewarm(G.pc, G.uber->prog, &G.lay, &st);
            }
        slot_start(sl);
    }
    return sl;
}

// The states a slot's program builds ahead (see mk_state), from its model's draws and the manifest; true when the state is new to the slot.
static bool slot_add_state(PSlot *sl, const GfxState *st)
{
    PState p = pack_state(st);
    for (u32 i = 0; i < sl->nwant; i++)
        if (!memcmp(&sl->want[i], &p, sizeof p)) return false;
    if (sl->nwant < MAX_WANT) sl->want[sl->nwant++] = p;
    return true;
}

static void slot_finish(PSlot *sl, GfxProgram *p)
{
    sl->job = NULL;
    f64 wall = (f64)(SDL_GetTicksNS() - sl->t0) * 1e-6;
    G.wall_ms_total += wall;
    if (!p) {
        sl->state = 3, G.nfail++;
        return;
    }
    G.compile_ms_total += p->front_ms + p->msl_ms + p->create_ms;
    if (p->cache_hit[0] && p->cache_hit[1]) G.cache_hits++;
    sl->mp = mpg_make(p);
    if (!sl->mp) {
        gfx_program_destroy(G.sdl, p);
        sl->state = 3, G.nfail++;
        return;
    }
    sl->state = 2;
    G.nready++;
    for (u32 i = 0; i < sl->nwant; i++) {
        GfxState st = unpack_state(&sl->want[i]);
        gfx_pipeline_prewarm(G.pc, p, &G.lay, &st);
    }
}

static void progs_poll(void)
{
    for (u32 i = 0; i < G.ncomp;) {
        PSlot *sl = &G.slot[G.comp[i]];
        GfxProgram *p = NULL;
        int r = gfx_shader_job_poll(sl->job, &p);
        if (r == 0) {
            i++;
            continue;
        }
        slot_finish(sl, r > 0 ? p : NULL);
        G.comp[i] = G.comp[--G.ncomp];
    }
}

void mesh_gpu_programs_pump(f64 budget_ms)
{
    progs_poll();
    if (budget_ms < 100.0) return;
    // a screenshot run or a bench's start: wait (bounded) for the builds the caller asked a long budget for
    u64 t0 = SDL_GetTicksNS(), lim = (u64)(budget_ms > 120000.0 ? 120000.0 : budget_ms) * 1000000ull;
    while ((G.ncomp || gfx_pipeline_cache_pending(G.pc)) && SDL_GetTicksNS() - t0 < lim) {
        SDL_Delay(1);
        progs_poll();
    }
}

u32 mesh_gpu_programs_pending(void)
{
    if (!G.ok) return 0;
    progs_poll();
    return G.ncomp + gfx_pipeline_cache_pending(G.pc);
}

void mesh_gpu_programs_stats(u32 *n, u32 *failed, f64 *compile_ms)
{
    *n = G.nready;
    *failed = G.nfail;
    *compile_ms = G.compile_ms_total;
}

// ---------------------------------------------------------------------------------------------------------------------------
// state of a draw -> a pipeline

static GfxBlendFactor bf(u8 f, GfxBlendFactor dflt)
{
    switch (f) {
    case RM_BF_ZERO: return GFX_BF_ZERO;
    case RM_BF_ONE: return GFX_BF_ONE;
    case RM_BF_SRC_COLOR: return GFX_BF_SRC_COLOR;
    case RM_BF_INV_SRC_COLOR: return GFX_BF_ONE_MINUS_SRC_COLOR;
    case RM_BF_DST_COLOR: return GFX_BF_DST_COLOR;
    case RM_BF_INV_DST_COLOR: return GFX_BF_ONE_MINUS_DST_COLOR;
    case RM_BF_SRC_ALPHA: return GFX_BF_SRC_ALPHA;
    case RM_BF_INV_SRC_ALPHA: return GFX_BF_ONE_MINUS_SRC_ALPHA;
    case RM_BF_DST_ALPHA: return GFX_BF_DST_ALPHA;
    case RM_BF_INV_DST_ALPHA: return GFX_BF_ONE_MINUS_DST_ALPHA;
    default: return dflt;
    }
}

typedef struct StCtx {
    SDL_GPUTextureFormat cf, df;
    bool no_depth, mirror, behind, flip;
    f32 tint_a;
    int capture;
} StCtx;

// mesh_gl.c's set_state, as a pipeline state. Returns false when the draw draws nothing (front and back both culled).
static bool mk_state(GfxState *st, const RmDraw *d, const StCtx *c)
{
    memset(st, 0, sizeof *st);
    *st = gfx_state_default(c->cf);
    st->depth_format = c->df;
    st->prim = GFX_PRIM_TRIANGLES;
    const bool dep = c->df != SDL_GPU_TEXTUREFORMAT_INVALID;
    st->depth_test = dep && !c->no_depth && c->capture != MESH_CAPTURE_WIRE_XRAY && (d->flags & RM_ZTEST);
    st->depth_func = c->behind ? GFX_CMP_GEQUAL : GFX_CMP_LEQUAL;
    // A blending draw writes depth only in the cut-out and opaque passes (layers 2 and 3: HSD's TEXEDGE draws update Z), or anywhere
    // with RM_ZWRITE_BLEND (GX's z update)
    st->depth_write = st->depth_test && (d->flags & RM_ZWRITE) && (!(d->flags & RM_BLEND) || d->layer >= 2 || (d->flags & RM_ZWRITE_BLEND));
    if (!st->depth_test) st->depth_func = GFX_CMP_ALWAYS, st->depth_write = false;
    if ((d->flags & RM_CULL_BACK) && (d->flags & RM_CULL_FRONT)) return false;
    st->cull = (d->flags & RM_CULL_BACK) ? GFX_CULL_BACK : (d->flags & RM_CULL_FRONT) ? GFX_CULL_FRONT : GFX_CULL_NONE;
    if (c->capture == MESH_CAPTURE_WIRE_XRAY && g_msh.xray_both) st->cull = GFX_CULL_NONE;   // (mesh_set_wire_xray_both: the far side's edges too)
    // The N64 and GX front faces are counter-clockwise in their screen space; a mirroring palette turns them over, and so does a
    // flipped target (its clip y is negated)
    st->front = (c->mirror != c->flip) ? GFX_FRONT_CW : GFX_FRONT_CCW;
    if (d->flags & RM_BLEND) {
        st->blend = true;
        st->src_color = bf(d->blend_src, GFX_BF_SRC_ALPHA);
        st->dst_color = bf(d->blend_dst, GFX_BF_ONE_MINUS_SRC_ALPHA);
        if (d->flags & RM_BLEND_SUB) st->src_color = GFX_BF_ONE, st->dst_color = GFX_BF_ONE;
    } else if (c->tint_a < 1.0F) {
        st->blend = true;
        st->src_color = GFX_BF_SRC_ALPHA, st->dst_color = GFX_BF_ONE_MINUS_SRC_ALPHA;
    }
    if (st->blend) {
        st->src_alpha = GFX_BF_ONE, st->dst_alpha = GFX_BF_ONE_MINUS_SRC_ALPHA;
        st->color_op = st->alpha_op = GFX_BO_ADD;
        if ((d->flags & RM_BLEND) && (d->flags & RM_BLEND_SUB)) {   // GX_BM_SUBTRACT: dst - src, the destination alpha kept
            st->color_op = GFX_BO_REVERSE_SUBTRACT;
            st->src_alpha = GFX_BF_ZERO, st->dst_alpha = GFX_BF_ONE;
        }
    }
    if (c->capture >= MESH_CAPTURE_NORMAL) st->blend = false;   // data layers: the front surface's, unblended
    if (c->capture == MESH_CAPTURE_ANCHOR) {   // (mesh_set_wire_in's anchors: one texel a triangle, every triangle whatever its facing)
        st->cull = GFX_CULL_NONE;
        st->depth_test = st->depth_write = false, st->depth_func = GFX_CMP_ALWAYS;
    }
    if ((d->flags & RM_DECAL) && !c->behind) {
        st->depth_bias = true;
        st->bias_constant = -2.0F, st->bias_slope = -1.0F;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------------
// textures and samplers

static SDL_GPUTexture *tex_make_levels(u32 w, u32 h, SDL_GPUTextureFormat f, SDL_GPUTextureType type, u32 depth, u32 levels);
static SDL_GPUTexture *tex_make(u32 w, u32 h, SDL_GPUTextureFormat f, SDL_GPUTextureType type, u32 depth)
{
    return tex_make_levels(w, h, f, type, depth, 1);
}

static SDL_GPUTexture *tex_make_levels(u32 w, u32 h, SDL_GPUTextureFormat f, SDL_GPUTextureType type, u32 depth, u32 levels)
{
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = type;
    ci.format = f;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w ? w : 1;
    ci.height = h ? h : 1;
    ci.layer_count_or_depth = depth ? depth : 1;
    ci.num_levels = levels ? levels : 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(G.sdl, &ci);
    if (!t) SDL_Log("mesh: texture %ux%u: %s", w, h, SDL_GetError());
    return t;
}

static bool tex_up_level(SDL_GPUTexture *t, u32 level, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d, const void *data, size_t size)
{
    G.nside++;
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = t, r.mip_level = level, r.x = x, r.y = y, r.z = z, r.w = w, r.h = h, r.d = d;
    return gfx_gpu_side_upload_texture(G.dev, &r, data, size);
}

static bool tex_up(SDL_GPUTexture *t, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d, const void *data, size_t size)
{
    return tex_up_level(t, 0, x, y, z, w, h, d, data, size);
}

// A per-draw table (a pool texture: the bone palette, the region transforms), written with the frame's others in one copy just before the
// frame is submitted (gfx_gpu_defer_upload_texture). Safe for the pools' textures: a pool hands a texture out once per frame in flight, and
// nothing else writes or releases them.
static bool tex_up_table(SDL_GPUTexture *t, u32 x, u32 y, u32 w, u32 h, const void *data, size_t size)
{
    G.nside++;
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = t, r.x = x, r.y = y, r.w = w, r.h = h, r.d = 1;
    return gfx_gpu_defer_upload_texture(G.dev, &r, data, size);
}

static SDL_GPUSamplerAddressMode addr(u8 w) { return w == RM_WRAP_CLAMP ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : w == RM_WRAP_MIRROR ? SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_REPEAT; }

static SDL_GPUSampler *sampler(bool linear, u8 ws, u8 wt)
{
    SDL_GPUSampler **s = &G.smp[linear ? 1 : 0][ws > 2 ? 0 : ws][wt > 2 ? 0 : wt];
    if (!*s) {
        SDL_GPUSamplerCreateInfo si;
        SDL_zero(si);
        si.min_filter = si.mag_filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = addr(ws), si.address_mode_v = addr(wt), si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.max_lod = 0.0F;
        *s = SDL_CreateGPUSampler(G.sdl, &si);
    }
    return *s;
}

// A model map's sampler: through its texture's mip chain (RmDraw.mip, lod_bias) or level 0 alone.
static SDL_GPUSampler *map_sampler(const RmDraw *d, int m)
{
    const bool linear = !(d->flags & RM_FILTER_POINT);
    const u8 ws = d->wrap[m][0] > 2 ? 0 : d->wrap[m][0], wt = d->wrap[m][1] > 2 ? 0 : d->wrap[m][1];
    const u8 mip = RM_MIP_MODE(d->mip[m]), an = RM_MIP_ANISO_LOG2(d->mip[m]) > 4 ? 4 : RM_MIP_ANISO_LOG2(d->mip[m]);
    if (mip == RM_MIP_NONE || mip > RM_MIP_LINEAR) return sampler(linear, ws, wt);
    const u32 key = (u32)linear | (u32)mip << 1 | (u32)ws << 3 | (u32)wt << 5 | (u32)(u8)d->lod_bias[m] << 8 | (u32)an << 16;
    for (u32 i = 0; i < G.nmsmp; i++)
        if (G.msmp[i].key == key) return G.msmp[i].s;
    if (G.nmsmp >= sizeof G.msmp / sizeof G.msmp[0]) return sampler(linear, ws, wt);
    SDL_GPUSamplerCreateInfo si;
    SDL_zero(si);
    si.min_filter = si.mag_filter = linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    si.mipmap_mode = mip == RM_MIP_LINEAR ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = addr(ws), si.address_mode_v = addr(wt), si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    si.mip_lod_bias = (f32)d->lod_bias[m] / 8.0F;
    si.min_lod = 0.0F;
    si.max_lod = 1000.0F;
    if (an && linear) si.enable_anisotropy = true, si.max_anisotropy = (f32)(1u << an);
    SDL_GPUSampler *x = SDL_CreateGPUSampler(G.sdl, &si);
    if (!x) return sampler(linear, ws, wt);
    G.msmp[G.nmsmp].key = key, G.msmp[G.nmsmp].s = x, G.nmsmp++;
    return x;
}

// the per-draw tables' textures (as mesh_gl.c's TexPool)
static SDL_GPUTexture *pool_new_tex(u32 w, u32 h) { return tex_make(w, h, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTURETYPE_2D, 1); }

static void pool_init(TexPool *p, u32 w, u32 h)
{
    memset(p, 0, sizeof *p);
    p->w = w, p->h = h;
    u32 bytes = w * h * 16u;
    p->max = POOL_BYTES / bytes;
    if (p->max < 4 * MESH_FRAMES_IN_FLIGHT) p->max = 4 * MESH_FRAMES_IN_FLIGHT;
}

static void pool_free(TexPool *p)
{
    for (u32 i = 0; i < p->n; i++)
        if (p->tex[i]) SDL_ReleaseGPUTexture(G.sdl, p->tex[i]);
    free(p->tex);
    free(p->epoch);
    memset(p, 0, sizeof *p);
}

static void tcache_clear(void)
{
    if (G.tcache_n) memset(G.tcache, 0, sizeof *G.tcache * TCACHE_SLOTS);
    G.tcache_n = 0, G.arena_used = 0;
}

static SDL_GPUTexture *pool_take(TexPool *p)
{
    u32 i = p->next;
    if (!p->n || G.epoch - p->epoch[i] < MESH_FRAMES_IN_FLIGHT) {
        if (p->n < p->max) {
            if (p->n == p->cap) {
                u32 cap = p->cap ? p->cap * 2 : 16;
                SDL_GPUTexture **t = realloc(p->tex, sizeof *t * cap);
                u32 *e = t ? realloc(p->epoch, sizeof *e * cap) : NULL;
                if (t) p->tex = t;
                if (e) p->epoch = e, p->cap = cap;
            }
            if (p->n < p->cap) {
                memmove(&p->tex[i + 1], &p->tex[i], sizeof *p->tex * (p->n - i));
                memmove(&p->epoch[i + 1], &p->epoch[i], sizeof *p->epoch * (p->n - i));
                p->tex[i] = pool_new_tex(p->w, p->h);
                p->n++;
            } else if (!p->n) {
                return G.none_f;
            } else {
                tcache_clear();
            }
        } else {
            tcache_clear();
        }
    }
    p->epoch[i] = G.epoch;
    p->next = (i + 1) % p->n;
    return p->tex[i];
}

static u64 tcache_hash(const f32 *d, u32 nf, u8 kind)
{
    u64 h = 0xcbf29ce484222325ull ^ ((u64)nf << 8) ^ kind;
    const u8 *b = (const u8 *)d;
    size_t n = (size_t)nf * 4, i = 0;
    for (; i + 8 <= n; i += 8) {
        u64 w;
        memcpy(&w, b + i, 8);
        h = (h ^ w) * 0x100000001b3ull;
        h ^= h >> 32;
    }
    if (i < n) {
        u32 w;
        memcpy(&w, b + i, 4);
        h = (h ^ w) * 0x100000001b3ull;
    }
    return h ^ (h >> 29);
}

static SDL_GPUTexture *tcache_find(const f32 *d, u32 nf, u8 kind, u64 h, u32 *slot)
{
    u32 s = (u32)h & (TCACHE_SLOTS - 1);
    for (;; s = (s + 1) & (TCACHE_SLOTS - 1)) {
        const TCacheEntry *e = &G.tcache[s];
        if (!e->used) break;
        if (e->hash == h && e->nf == nf && e->kind == kind && !memcmp(G.arena + e->off, d, sizeof(f32) * nf)) return e->tex;
    }
    *slot = s;
    return NULL;
}

static void tcache_add(u32 slot, const f32 *d, u32 nf, u8 kind, u64 h, SDL_GPUTexture *tex)
{
    if (G.tcache_n >= TCACHE_MAX || nf > TCACHE_ARENA - G.arena_used) return;
    G.tcache[slot] = (TCacheEntry){ .hash = h, .nf = nf, .off = G.arena_used, .tex = tex, .kind = kind, .used = 1 };
    memcpy(G.arena + G.arena_used, d, sizeof(f32) * nf);
    G.arena_used += nf;
    G.tcache_n++;
}

// ---------------------------------------------------------------------------------------------------------------------------
// init and shutdown

static const char *kClrGLSL =
    "#ifdef VERTEX\n"
    "void main() {\n"
    "    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 1.0, 1.0);\n"   // the far plane: depth 1 (the GL-clip prelude maps z = 1 to 1)
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "uniform vec4 u_col;\n"
    "out vec4 o_col;\n"
    "void main() { o_col = u_col; }\n"
    "#endif\n";

// mesh_viewport_mask's quads: two triangles from four corners (u_a: corners 0 and 1, u_b: 2 and 3; GL clip space), at the near plane.
static const char *kMaskGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_a;\n"
    "uniform vec4 u_b;\n"
    "void main() {\n"
    "    int i = gl_VertexID;\n"
    "    int k = i == 3 ? 0 : i == 4 ? 2 : i == 5 ? 3 : i;\n"
    "    vec2 p = k == 0 ? u_a.xy : k == 1 ? u_a.zw : k == 2 ? u_b.xy : u_b.zw;\n"
    "    gl_Position = vec4(p, -1.0, 1.0);\n"   // the near plane: depth 0
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "out vec4 o_col;\n"
    "void main() { o_col = vec4(0.0); }\n"
    "#endif\n";

static const char *kImgGPUGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_clip;\n"
    "uniform vec4 u_uvr;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "    int i = gl_VertexID;\n"
    "    bool r = (i == 1 || i == 2 || i == 4), b = (i == 2 || i == 4 || i == 5);\n"   // (0,0) (1,0) (1,1) (0,0) (1,1) (0,1)
    "    gl_Position = vec4(r ? u_clip.z : u_clip.x, b ? u_clip.w : u_clip.y, 0.0, 1.0);\n"
    "    v_uv = vec2(r ? u_uvr.z : u_uvr.x, b ? u_uvr.w : u_uvr.y);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_tint;\n"
    "out vec4 o_col;\n"
    "void main() { o_col = texture(u_tex, v_uv) * u_tint; }\n"
    "#endif\n";

static SDL_GPUTextureFormat fmt_f32(void) { return SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT; }
static SDL_GPUTextureFormat fmt_8(void) { return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; }

static GfxState clr_state(SDL_GPUTextureFormat cf, SDL_GPUTextureFormat df, bool colour)
{
    GfxState s = gfx_state_default(cf);
    s.depth_format = df;
    if (df != SDL_GPU_TEXTUREFORMAT_INVALID) s.depth_test = true, s.depth_write = true, s.depth_func = GFX_CMP_ALWAYS;
    s.color_mask = colour ? 0 : 0x10;   // (a mask with no colour bit: depth only)
    return s;
}

bool mesh_gpu_init(void)
{
    memset(&G, 0, sizeof G);
    G.dev = gfx_gpu_current();
    if (!G.dev) return false;
    G.sdl = gfx_gpu_device(G.dev);
    G.pc = gfx_gpu_pipelines(G.dev);
    G.spec = -1;
    GfxVertexLayout *l = &G.lay;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(RmVertex);
    l->nattrs = 7;
#define ATTR(i, field, fmt) l->attr[i].location = i, l->attr[i].buffer = 0, l->attr[i].offset = (u32)offsetof(RmVertex, field), l->attr[i].format = fmt
    ATTR(0, pos, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3);
    ATTR(1, uv0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2);
    ATTR(2, uv1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2);
    ATTR(3, color, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    ATTR(4, bone, SDL_GPU_VERTEXELEMENTFORMAT_USHORT2);
    ATTR(5, nrm, SDL_GPU_VERTEXELEMENTFORMAT_BYTE4);
    ATTR(6, uv2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4);
#undef ATTR
    // the shared program (no specialisation): built here, on the calling thread (start-up), never lazily
    GfxProgram *up = NULL;
    GfxShaderDesc ud = { mesh_glsl_src(), "#define SM_GL_CLIP 1\n", "mesh uber", GFX_OPT_DEFAULT };
    if (!gfx_shader_compile(G.sdl, &ud, &up)) return false;
    G.uber = mpg_make(up);
    if (!G.uber) return false;
    gpu2d_compile(G.dev, kClrGLSL, "mesh clear", &G.clr);
    gpu2d_compile(G.dev, kImgGPUGLSL, "mesh image", &G.img);
    gpu2d_compile(G.dev, kMaskGLSL, "mesh mask", &G.msk);
    if (!G.clr || !G.img) return false;
    for (int c = 0; c < BONE_CLASSES; c++) pool_init(&G.bones_pool[c], 3 * BONE_ROW, 1u << c);
    pool_init(&G.rtab_pool, RTAB_W, 1);
    G.tcache = calloc(TCACHE_SLOTS, sizeof *G.tcache);
    G.arena = malloc(sizeof(f32) * TCACHE_ARENA);
    if (!G.tcache || !G.arena) return false;
    G.epoch = MESH_FRAMES_IN_FLIGHT;
    {   // the stand-ins
        static const f32 zero[3 * BONE_ROW * 4];
        G.none_f = tex_make(3 * BONE_ROW, 1, SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT, SDL_GPU_TEXTURETYPE_2D, 1);
        tex_up(G.none_f, 0, 0, 0, 3 * BONE_ROW, 1, 1, zero, sizeof zero);
        G.bones_tex = G.none_f;
        const u8 white[4] = { 255, 255, 255, 255 }, z[4] = { 0, 0, 0, 0 };
        G.white = tex_make(1, 1, fmt_8(), SDL_GPU_TEXTURETYPE_2D, 1);
        tex_up(G.white, 0, 0, 0, 1, 1, 1, white, 4);
        G.blank = tex_make(1, 1, fmt_8(), SDL_GPU_TEXTURETYPE_2D, 1);
        tex_up(G.blank, 0, 0, 0, 1, 1, 1, "\0\0\0\0", 4);
        G.white3d = tex_make(1, 1, fmt_8(), SDL_GPU_TEXTURETYPE_3D, 1);
        tex_up(G.white3d, 0, 0, 0, 1, 1, 1, white, 4);
        G.zero_r8 = tex_make(1, 1, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, 1);
        tex_up(G.zero_r8, 0, 0, 0, 1, 1, 1, z, 1);
        SDL_GPUSamplerCreateInfo si;
        SDL_zero(si);
        si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
        si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        G.smp_lut = SDL_CreateGPUSampler(G.sdl, &si);
    }
    // pipelines built at start-up: the shared program for the opaque and blended states of the screen and the canvas, the clears and the
    // image draw for every format a pass may have (a pipeline is never built in a frame)
    const SDL_GPUTextureFormat cfs[3] = { gfx_gpu_screen_format(G.dev), fmt_8(), fmt_f32() };
    const SDL_GPUTextureFormat dfs[2] = { gfx_gpu_depth_format(), SDL_GPU_TEXTUREFORMAT_INVALID };
    for (int c = 0; c < 3; c++) {
        if (c == 1 && cfs[1] == cfs[0]) continue;
        for (int d = 0; d < 2; d++) {
            GfxState s = clr_state(cfs[c], dfs[d], true);
            gfx_pipeline_prewarm_sync(G.pc, G.clr, NULL, &s);
            if (d == 0) {
                s = clr_state(cfs[c], dfs[d], false);
                gfx_pipeline_prewarm_sync(G.pc, G.clr, NULL, &s);
                if (G.msk) gfx_pipeline_prewarm_sync(G.pc, G.msk, NULL, &s);
            }
            if (c < 2) {
                s = gpu2d_state(cfs[c], dfs[d], GFX_PRIM_TRIANGLES, G2D_ALPHA);
                gfx_pipeline_prewarm_sync(G.pc, G.img, NULL, &s);
            }
        }
    }
    for (int flip = 0; flip < 2; flip++)
        for (int c = 0; c < (flip ? 2 : 2); c++) {
            if (c == 1 && cfs[1] == cfs[0]) continue;
            StCtx sc = { cfs[c], dfs[0], false, false, false, flip != 0, 1.0F, 0 };
            RmDraw d;
            memset(&d, 0, sizeof d);
            d.flags = RM_ZTEST | RM_ZWRITE;
            GfxState s;
            if (mk_state(&s, &d, &sc)) gfx_pipeline_prewarm_sync(G.pc, G.uber->prog, &G.lay, &s);
            d.flags |= RM_BLEND;
            if (mk_state(&s, &d, &sc)) gfx_pipeline_prewarm_sync(G.pc, G.uber->prog, &G.lay, &s);
        }
    G.ok = true;
    man_load();
    return true;
}

static SDL_AtomicInt s_warm_live, s_warm_cancel;
void mesh_gpu_shutdown(void)
{
    if (!G.dev) return;
    SDL_SetAtomicInt(&s_warm_cancel, 1);   // (the shader job's builds ahead: the queued ones end at once, the running ones finish)
    for (u64 t0 = SDL_GetTicksNS(); SDL_GetAtomicInt(&s_warm_live) > 0 && SDL_GetTicksNS() - t0 < 10000000000ull;) SDL_Delay(1);
    SDL_SetAtomicInt(&s_warm_cancel, 0);
    man_save();
    free(G.man);
    while (G.ncomp) {   // (jobs in flight: let them finish; their programs are dropped)
        progs_poll();
        SDL_Delay(1);
    }
    for (u32 i = 0; G.slot && i < PROG_SLOTS; i++) mpg_free(G.slot[i].mp);
    free(G.slot);
    free(G.comp);
    mpg_free(G.uber);
    if (G.clr) gfx_program_destroy(G.sdl, G.clr);
    if (G.img) gfx_program_destroy(G.sdl, G.img);
    if (G.msk) gfx_program_destroy(G.sdl, G.msk);
    for (int c = 0; c < BONE_CLASSES; c++) pool_free(&G.bones_pool[c]);
    pool_free(&G.rtab_pool);
    SDL_GPUTexture *ts[] = { G.none_f, G.white, G.white3d, G.zero_r8, G.blank };
    for (int i = 0; i < 5; i++)
        if (ts[i]) SDL_ReleaseGPUTexture(G.sdl, ts[i]);
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 3; b++)
            for (int c = 0; c < 3; c++)
                if (G.smp[a][b][c]) SDL_ReleaseGPUSampler(G.sdl, G.smp[a][b][c]);
    if (G.smp_lut) SDL_ReleaseGPUSampler(G.sdl, G.smp_lut);
    for (u32 i = 0; i < G.nmsmp; i++) SDL_ReleaseGPUSampler(G.sdl, G.msmp[i].s);
    free(G.tcache);
    free(G.arena);
    memset(&G, 0, sizeof G);
}

void mesh_gpu_frame_end(void)
{
    if (!G.ok) return;
    progs_poll();
    G.epoch++;
    tcache_clear();
    if (++G.frames % 600 == 0) man_save();
    // $SM_MESH_STATS: the model pass's CPU time on this backend, every 300 frames (a bench's number)
    static int stats = -1;
    if (stats < 0) stats = SDL_getenv("SM_MESH_STATS") != NULL;
    G.cpu_ns_total += G.cpu_ns, G.nside_total += G.nside, G.ndraw_total += G.draws, G.ncall_total += G.draw_calls;
    G.cpu_ns = 0, G.nside = 0, G.draws = 0, G.draw_calls = 0;
    if (stats && G.frames % 300 == 0) {
        SDL_Log("mesh: %u frames: %.3f ms CPU a frame in mesh_draw, %.1f mesh_draw calls and %.1f draws a frame, %.1f side uploads a frame, %u late states, %u skipped draws, %u programs, %u pipelines in the registry (all renderers)",
                300u, (f64)G.cpu_ns_total * 1e-6 / 300.0, (f64)G.ncall_total / 300.0, (f64)G.ndraw_total / 300.0, (f64)G.nside_total / 300.0, G.nlate, G.nskipped, G.nready, gfx_pipeline_cache_count(G.pc));
        G.cpu_ns_total = 0, G.nside_total = 0, G.ndraw_total = 0, G.ncall_total = 0;
    }
}

// ---------------------------------------------------------------------------------------------------------------------------
// models

void mesh_gpu_programs_want(const RmModel *m)
{
    if (!G.ok || !spec_on()) return;
    // The states a model's draws have, in the views a match and the select screen draw them in: the screen's pass with depth, the same with
    // the depth buffer off (the layered backgrounds: MeshView.no_depth), and the drop shadow's (GEQUAL, faded: mesh_set_depth_behind, tint
    // below 1); on a live BGRA swapchain the character select's RGBA8 canvas too.
    SDL_GPUTextureFormat cfs[2] = { gfx_gpu_screen_format(G.dev), fmt_8() };
    const int nf = cfs[0] == cfs[1] ? 1 : 2;
    for (u32 i = 0; m && i < m->nd; i++) {
        ProgKey k;
        mesh_prog_key(&k, &m->d[i], mesh_draw_has(&m->d[i]), 0);
        PSlot *sl = prog_want(&k);
        for (int f = 0; sl && f < nf; f++)
            for (int ctx = 0; ctx < 3; ctx++) {
                StCtx c = { cfs[f], gfx_gpu_depth_format(), ctx == 1, false, ctx == 2, false, ctx == 2 ? 0.7F : 1.0F, 0 };
                GfxState st;
                if (!mk_state(&st, &m->d[i], &c)) continue;
                slot_add_state(sl, &st);
                gfx_pipeline_prewarm(G.pc, G.uber->prog, &G.lay, &st);   // (the shared program draws a material until its own is ready)
                if (sl->state == 2) gfx_pipeline_prewarm(G.pc, sl->mp->prog, &G.lay, &st);   // (a key already built: this state may be new)
            }
    }
}

void mesh_gpu_programs_want_target(const RmModel *m)
{
    if (!G.ok || !spec_on()) return;
    // a MeshTarget is RGBA8 (RGBA32F for the captures: not planned ahead) with depth, drawn flipped
    for (u32 i = 0; m && i < m->nd; i++) {
        ProgKey k;
        mesh_prog_key(&k, &m->d[i], mesh_draw_has(&m->d[i]), 0);
        PSlot *sl = prog_want(&k);
        StCtx c = { fmt_8(), gfx_gpu_depth_format(), false, false, false, true, 1.0F, 0 };
        GfxState st;
        if (!sl || !mk_state(&st, &m->d[i], &c)) continue;
        slot_add_state(sl, &st);
        gfx_pipeline_prewarm(G.pc, G.uber->prog, &G.lay, &st);
        if (sl->state == 2) gfx_pipeline_prewarm(G.pc, sl->mp->prog, &G.lay, &st);
    }
}

MeshGpu *mesh_gpu_upload_begin(const RmModel *m)
{
    if (!G.ok) return NULL;
    MeshGpu *g = calloc(1, sizeof *g);
    struct GpuMesh *x = calloc(1, sizeof *x);
    g->x = x;
    x->nv = m->nv;
    SDL_GPUBufferCreateInfo bi;
    SDL_zero(bi);
    bi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    bi.size = (u32)((m->nv ? m->nv : 1) * sizeof(RmVertex));
    x->vb = SDL_CreateGPUBuffer(G.sdl, &bi);
    if (!x->vb) SDL_Log("mesh: vertex buffer (%u bytes): %s", bi.size, SDL_GetError());
    // (in pieces: one transfer buffer a piece)
    for (size_t off = 0; m->nv && off < (size_t)m->nv * sizeof(RmVertex);) {
        size_t n = (size_t)m->nv * sizeof(RmVertex) - off;
        if (n > (32u << 20)) n = 32u << 20;
        if (x->vb) gfx_gpu_side_upload_buffer(G.dev, x->vb, (u32)off, (const u8 *)m->v + off, (u32)n);
        off += n;
    }
    g->bytes = m->nv * sizeof(RmVertex);
    g->ntex = m->nt;
    u32 nt = m->nt ? m->nt : 1;
    x->tex = calloc(nt, sizeof *x->tex);
    x->tex_target = calloc(nt, sizeof *x->tex_target);
    g->tex_levels = calloc(nt, 1);
    x->rmap = calloc(nt, sizeof *x->rmap);
    g->rmap = calloc(nt, sizeof *g->rmap);   // (flags: mesh_has_regions)
    g->nd = m->nd;
    g->d = malloc(sizeof *g->d * (m->nd ? m->nd : 1));
    memcpy(g->d, m->d, sizeof *g->d * m->nd);
    g->np = m->np;
    g->p = malloc(sizeof *g->p * (m->np ? m->np : 1));
    memcpy(g->p, m->p, sizeof *g->p * m->np);
    if (!g_msh.lazy_programs) mesh_gpu_programs_want(m);
    return g;
}

bool mesh_gpu_upload_step(MeshGpu *g, const RmModel *m, MeshUploadCursor *cur, size_t max_bytes)
{
    if (!G.ok || !g || !g->x) return true;
    size_t sent = 0;
    // cur->row counts rows down the texture's whole chain: level 0's, then level 1's ...
    while (cur->tex < m->nt && cur->tex < g->ntex) {
        const RmTexture *t = &m->t[cur->tex];
        const u32 levels = rm_texture_levels(t);
        if (cur->row == 0) {
            g->x->tex[cur->tex] = tex_make_levels(t->w, t->h, fmt_8(), SDL_GPU_TEXTURETYPE_2D, 1, levels);
            if (g->tex_levels) g->tex_levels[cur->tex] = (u8)levels;
        }
        SDL_GPUTexture *tx = g->x->tex[cur->tex];
        u32 l = 0, r0 = 0;   // the level the cursor is in, and the chain row its first row is
        while (l + 1 < levels && cur->row >= r0 + rm_level_dim(t->h, l)) r0 += rm_level_dim(t->h, l), l++;
        const u32 lw = rm_level_dim(t->w, l), lh = rm_level_dim(t->h, l), row = cur->row - r0;
        size_t row_bytes = (size_t)lw * 4;
        u32 rows = lh - row;
        if (max_bytes != SIZE_MAX && row_bytes) {
            size_t left = max_bytes > sent ? max_bytes - sent : 0;
            u32 fit = (u32)(left / row_bytes);
            if (fit < 1) fit = 1;
            if (fit < rows) rows = fit;
        }
        const u8 *base = t->rgba ? t->rgba + rm_texture_level(t->w, t->h, l) : NULL;
        if (tx && base && rows) tex_up_level(tx, l, 0, row, 0, lw, rows, 1, base + row_bytes * row, row_bytes * rows);
        sent += row_bytes * rows;
        cur->row += rows;
        if (l + 1 >= levels && row + rows >= lh) {
            g->bytes += rm_chain_bytes(t->w, t->h, levels);
            cur->tex++;
            cur->row = 0;
        }
        if (sent >= max_bytes) break;
    }
    return cur->tex >= m->nt || cur->tex >= g->ntex;
}

void mesh_gpu_destroy(MeshGpu *g)
{
    if (!g) return;
    struct GpuMesh *x = g->x;
    if (x && G.sdl) {
        if (x->vb) SDL_ReleaseGPUBuffer(G.sdl, x->vb);
        for (u32 i = 0; i < g->ntex; i++) {
            if (x->tex[i]) gfx_gpu_upload_forget(G.dev, x->tex[i]), SDL_ReleaseGPUTexture(G.sdl, x->tex[i]);   // (a queued copy into it dropped first)
            if (x->rmap[i]) gfx_gpu_upload_forget(G.dev, x->rmap[i]), SDL_ReleaseGPUTexture(G.sdl, x->rmap[i]);
        }
        free(x->tex);
        free(x->tex_target);
        free(x->rmap);
        free(x);
    }
    free(g->tex_levels);
    free(g->rmap);
    free(g->dreg);
    free(g->dfog);
    free(g->d);
    free(g->d0);
    free(g->p);
    free(g);
}

void mesh_gpu_set_regions(MeshGpu *g, s32 tex, const u8 *ids, u32 w, u32 h)
{
    if (!G.ok || !g || !g->x || tex < 0 || (u32)tex >= g->ntex) return;
    SDL_GPUTexture **r = &g->x->rmap[tex];
    if (*r && (!ids || !w || !h)) {
        SDL_ReleaseGPUTexture(G.sdl, *r);
        *r = NULL;
        g->rmap[tex] = 0;
        return;
    }
    if (!ids || !w || !h) return;
    if (*r) SDL_ReleaseGPUTexture(G.sdl, *r);   // (a new map: GL's glTexImage2D re-specifies the storage)
    *r = tex_make(w, h, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D, 1);
    if (*r) tex_up(*r, 0, 0, 0, w, h, 1, ids, (size_t)w * h);
    g->rmap[tex] = 1;
    g->bytes += (size_t)w * h;
}

void mesh_gpu_set_texture_target(MeshGpu *g, s32 tex, const MeshTarget *t)
{
    if (g && g->x && tex >= 0 && (u32)tex < g->ntex) g->x->tex_target[tex] = t && t->gt ? gfx_gpu_target_texture((const GfxTarget *)t->gt) : NULL;
}

MeshLut *mesh_gpu_lut_create(const u8 *rgb, u32 n)
{
    if (!G.ok || !rgb || n < 2 || n > 64) return NULL;
    MeshLut *l = calloc(1, sizeof *l);
    size_t cnt = (size_t)n * n * n;
    u8 *rgba = malloc(cnt * 4);
    for (size_t i = 0; i < cnt; i++) rgba[i * 4] = rgb[i * 3], rgba[i * 4 + 1] = rgb[i * 3 + 1], rgba[i * 4 + 2] = rgb[i * 3 + 2], rgba[i * 4 + 3] = 255;
    SDL_GPUTexture *t = tex_make(n, n, fmt_8(), SDL_GPU_TEXTURETYPE_3D, n);
    if (t) tex_up(t, 0, 0, 0, n, n, n, rgba, cnt * 4);
    free(rgba);
    l->gt = t;
    return l;
}

MeshLut *mesh_gpu_ibl_create(const u8 *rgba, u32 w, u32 h)
{
    if (!G.ok || !rgba || !w || !h) return NULL;
    MeshLut *l = calloc(1, sizeof *l);
    SDL_GPUTexture *t = tex_make(w, h, fmt_8(), SDL_GPU_TEXTURETYPE_2D, 1);
    if (t) tex_up(t, 0, 0, 0, w, h, 1, rgba, (size_t)w * h * 4);
    l->gt = t;
    return l;
}

void mesh_gpu_lut_destroy(MeshLut *l)
{
    if (!l) return;
    if (l->gt && G.sdl) SDL_ReleaseGPUTexture(G.sdl, (SDL_GPUTexture *)l->gt);
    free(l);
}

// ---------------------------------------------------------------------------------------------------------------------------
// viewport, scissor, clears

static bool pass_target_size(u32 *w, u32 *h)
{
    GfxTarget *t;
    if (!gfx_gpu_pass_active_target(G.dev, &t)) return false;
    gfx_target_size(t, w, h);
    return true;
}

// Set what mesh_viewport / mesh_scissor asked for on the open pass (a new pass has the default: the whole target, no cut).
static void apply_vs(SDL_GPURenderPass *rp)
{
    u32 tw, th;
    if (!pass_target_size(&tw, &th)) return;
    const u32 serial = gfx_gpu_pass_serial(G.dev);
    if (!G.dirty && serial == G.applied_serial) return;
    G.applied_serial = serial, G.dirty = false;
    if (G.vp_valid) {
        SDL_GPUViewport v;
        v.x = (f32)G.vp[0];
        v.y = G.flip ? (f32)G.vp[1] : (f32)((s32)th - G.vp[1] - G.vp[3]);
        v.w = (f32)G.vp[2], v.h = (f32)G.vp[3];
        v.min_depth = 0.0F, v.max_depth = 1.0F;
        SDL_SetGPUViewport(rp, &v);
    }
    SDL_Rect r;
    if (G.sc_on) {
        r.x = G.sc[0], r.w = G.sc[2] > 0 ? G.sc[2] : 0, r.h = G.sc[3] > 0 ? G.sc[3] : 0;
        r.y = G.flip ? G.sc[1] : (s32)th - G.sc[1] - r.h;
    } else {
        r.x = 0, r.y = 0, r.w = (int)tw, r.h = (int)th;
    }
    SDL_SetGPUScissor(rp, &r);
}

// Put what mesh_viewport / mesh_scissor asked for on the open pass `rp` (a no-op on a pass that has it): the effects pass (vfx_gpu.c) draws under the same cut as the models.
void mesh_gpu_apply_vs(SDL_GPURenderPass *rp);
void mesh_gpu_apply_vs(SDL_GPURenderPass *rp)
{
    if (rp && G.ok) apply_vs(rp);
}

static SDL_GPURenderPass *pass_now(void)
{
    SDL_GPURenderPass *rp = gfx_gpu_pass(G.dev);
    if (rp) apply_vs(rp);
    return rp;
}

// A full-viewport triangle at the far plane under the current scissor: the colour (when `colour`) and the depth cleared there.
static void clear_draw(bool colour, f32 r, f32 g, f32 b)
{
    SDL_GPURenderPass *rp = pass_now();
    SDL_GPUTextureFormat cf, df;
    if (!rp || !gfx_gpu_pass_formats(G.dev, &cf, &df)) return;
    if (!colour && df == SDL_GPU_TEXTUREFORMAT_INVALID) return;
    GfxState s = clr_state(cf, df, colour);
    SDL_GPUGraphicsPipeline *pl = gfx_pipeline_get(G.pc, G.clr, NULL, &s);
    if (!pl) return;
    u32 tw, th;
    pass_target_size(&tw, &th);
    SDL_GPUViewport v = { 0, 0, (f32)tw, (f32)th, 0.0F, 1.0F };   // (glClear is not cut by the viewport, only by the scissor)
    SDL_SetGPUViewport(rp, &v);
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 col[4] = { r, g, b, 1.0F };
    gpu2d_set(&u, G.clr, GFX_STAGE_FRAGMENT, "u_col", col, 16);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    gpu2d_push(gfx_gpu_cmdbuf(G.dev), G.clr, &u);
    SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
    drawlog_draw("clear", 3, &s, NULL, colour ? "colour" : "depth");
    G.dirty = true;   // (the viewport is put back by the next apply)
    apply_vs(rp);
}

void mesh_gpu_clear_color(f32 r, f32 g, f32 b)
{
    if (!G.ok || g_msh.suppress) return;
    clear_draw(true, r, g, b);
}

void mesh_gpu_clear_depth(void)
{
    if (!G.ok || g_msh.suppress) return;
    clear_draw(false, 0, 0, 0);
}

void mesh_gpu_viewport_mask(const f32 *xy, s32 n)
{
    G.nmask = xy && n >= 3 && n <= MESH_MASK_MAX ? n : 0;
    if (G.nmask) memcpy(G.mask, xy, sizeof(f32) * 2 * (size_t)n);
}

// The mask's outside (the ring between the polygon and a copy of it grown far past any viewport) at the near plane, depth only, under the
// current scissor: what the next draws put there fails the depth test.
static void mask_draw(void)
{
    SDL_GPURenderPass *rp = pass_now();
    SDL_GPUTextureFormat cf, df;
    if (!rp || !G.msk || G.flip || !gfx_gpu_pass_formats(G.dev, &cf, &df) || df == SDL_GPU_TEXTUREFORMAT_INVALID) return;
    GfxState s = clr_state(cf, df, false);
    SDL_GPUGraphicsPipeline *pl = gfx_pipeline_get(G.pc, G.msk, NULL, &s);
    u32 tw, th;
    if (!pl || !pass_target_size(&tw, &th)) return;
    SDL_GPUViewport v = { 0, 0, (f32)tw, (f32)th, 0.0F, 1.0F };
    SDL_SetGPUViewport(rp, &v);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    f32 cx = 0.0F, cy = 0.0F;
    for (s32 k = 0; k < G.nmask; k++) cx += G.mask[2 * k], cy += G.mask[2 * k + 1];
    cx /= (f32)G.nmask, cy /= (f32)G.nmask;
    const f32 sx = 2.0F / (f32)tw, sy = 2.0F / (f32)th, grow = 64.0F;
    for (s32 k = 0; k < G.nmask; k++) {
        const f32 *p0 = &G.mask[2 * k], *p1 = &G.mask[2 * ((k + 1) % G.nmask)];
        const f32 a[4] = { p0[0] * sx - 1.0F, p0[1] * sy - 1.0F, p1[0] * sx - 1.0F, p1[1] * sy - 1.0F };
        const f32 b[4] = { (cx + (p1[0] - cx) * grow) * sx - 1.0F, (cy + (p1[1] - cy) * grow) * sy - 1.0F,
                           (cx + (p0[0] - cx) * grow) * sx - 1.0F, (cy + (p0[1] - cy) * grow) * sy - 1.0F };
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        gpu2d_set(&u, G.msk, GFX_STAGE_VERTEX, "u_a", a, 16);
        gpu2d_set(&u, G.msk, GFX_STAGE_VERTEX, "u_b", b, 16);
        gpu2d_push(gfx_gpu_cmdbuf(G.dev), G.msk, &u);
        SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    }
    drawlog_draw("mask", 6 * G.nmask, &s, NULL, "depth");
    G.dirty = true;   // (the viewport is put back by the next apply)
    apply_vs(rp);
}

void mesh_gpu_clear_depth_masked(void)
{
    if (!G.ok || g_msh.suppress) return;
    clear_draw(false, 0, 0, 0);
    if (G.nmask) mask_draw();
}

void mesh_gpu_viewport(s32 x, s32 y, s32 w, s32 h, bool clear_depth)
{
    if (!G.ok) return;
    G.vp[0] = x, G.vp[1] = y, G.vp[2] = w, G.vp[3] = h;
    G.vp_valid = true;
    G.sc[0] = x, G.sc[1] = y, G.sc[2] = w, G.sc[3] = h;
    G.sc_on = true;
    G.dirty = true;
    SDL_GPURenderPass *rp = pass_now();
    if (rp && clear_depth) {
        clear_draw(false, 0, 0, 0);
        if (G.nmask) mask_draw();
    }
}

void mesh_gpu_scissor(bool on, s32 x, s32 y, s32 w, s32 h)
{
    if (!G.ok) return;
    G.sc_on = on;
    if (on) G.sc[0] = x, G.sc[1] = y, G.sc[2] = w, G.sc[3] = h;
    G.dirty = true;
    pass_now();
}

void mesh_gpu_viewport_reset(u32 fb_w, u32 fb_h)
{
    if (!G.ok) return;
    G.vp[0] = 0, G.vp[1] = 0, G.vp[2] = (s32)fb_w, G.vp[3] = (s32)fb_h;
    G.vp_valid = true;
    G.sc_on = false;
    G.dirty = true;
    pass_now();
}

void mesh_gpu_viewport_forget(void)
{
    if (!G.ok) return;
    G.vp_valid = false;
    G.sc_on = false;
    G.dirty = true;
}

void mesh_gpu_viewport_get(s32 out[4])
{
    u32 tw = 0, th = 0;
    if (G.vp_valid) {
        for (int i = 0; i < 4; i++) out[i] = G.vp[i];
    } else if (G.ok && pass_target_size(&tw, &th)) {
        out[0] = 0, out[1] = 0, out[2] = (s32)tw, out[3] = (s32)th;
    } else {
        for (int i = 0; i < 4; i++) out[i] = 0;
    }
}

// ---------------------------------------------------------------------------------------------------------------------------
// targets

MeshTarget *mesh_gpu_target_create(u32 w, u32 h, bool fl)
{
    if (!G.ok) return NULL;
    GfxTarget *gt = gfx_target_create(G.dev, w, h, fl ? GFX_FMT_RGBA32F : GFX_FMT_RGBA8, true);
    if (!gt) return NULL;
    MeshTarget *t = calloc(1, sizeof *t);
    t->w = w, t->h = h, t->fl = fl, t->gt = gt;
    return t;
}

uintptr_t mesh_gpu_target_native(const MeshTarget *t) { return t && t->gt ? (uintptr_t)gfx_gpu_target_texture((const GfxTarget *)t->gt) : 0; }

uintptr_t mesh_gpu_blank_native(void) { return (uintptr_t)G.blank; }

void mesh_gpu_target_destroy(MeshTarget *t)
{
    if (!t) return;
    if (t->rb && G.dev) gfx_gpu_readback_destroy(G.dev, (GfxReadback *)t->rb);
    if (t->gt && G.dev) gfx_target_destroy(G.dev, (GfxTarget *)t->gt);
    free(t);
}

bool mesh_gpu_target_read(MeshTarget *t, f32 *rgba)
{
    if (!G.ok || !t || !t->fl || !t->gt) return false;
    // (rows: the target's memory is GL's: row 0 is the bottom; every pass into it was a flipped one)
    bool ok = gfx_target_read(G.dev, (GfxTarget *)t->gt, rgba);
    G.epoch += MESH_FRAMES_IN_FLIGHT;   // (the GPU has done everything before: the tables' textures are all free again)
    tcache_clear();
    return ok;
}

bool mesh_gpu_target_write(MeshTarget *t, const f32 *rgba, u32 rows)
{
    if (!G.ok || !t || !t->fl || !t->gt || !rgba || !rows || rows > t->h) return false;
    SDL_GPUTextureRegion reg;
    SDL_zero(reg);
    reg.texture = gfx_gpu_target_texture((const GfxTarget *)t->gt);
    reg.w = t->w, reg.h = rows, reg.d = 1;
    return reg.texture && gfx_gpu_upload_texture(G.dev, &reg, rgba, (size_t)t->w * rows * 16u);   // (the upload ring: copied before the next pass)
}

bool mesh_gpu_target_read_start(MeshTarget *t)
{
    if (!G.ok || !t || !t->fl || !t->gt) return false;
    if (!t->rb) t->rb = gfx_gpu_readback_create(G.dev, t->w * t->h * 16u);
    return t->rb && gfx_gpu_readback_start(G.dev, (GfxReadback *)t->rb, gfx_gpu_target_texture((const GfxTarget *)t->gt), t->w, t->h, 16u);
}

int mesh_gpu_target_read_poll(MeshTarget *t, f32 *rgba)
{
    if (!G.ok || !t || !t->rb) return -1;
    if (gfx_gpu_readback_poll(G.dev, (GfxReadback *)t->rb, rgba, t->w * t->h * 16u)) return 1;
    return gfx_gpu_readback_busy((const GfxReadback *)t->rb) ? 0 : -1;
}

static GfxPassDesc target_pass(MeshTarget *t, f32 r, f32 g, f32 b, f32 a)
{
    GfxPassDesc pd;
    memset(&pd, 0, sizeof pd);
    pd.target = (GfxTarget *)t->gt;
    pd.color_load = GFX_LOAD_CLEAR;
    pd.clear_color[0] = r, pd.clear_color[1] = g, pd.clear_color[2] = b, pd.clear_color[3] = a;
    pd.depth_load = GFX_LOAD_CLEAR;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    return pd;
}

void mesh_gpu_target_clear(MeshTarget *t, f32 r, f32 g, f32 b, f32 a)
{
    if (!G.ok || !t || !t->gt) return;
    GfxPassDesc pd = target_pass(t, r, g, b, a);
    if (gfx_gpu_pass_push(G.dev, &pd)) gfx_gpu_pass_pop(G.dev);
}

// Whether meshes draw upside down (a pushed mesh target is flipped); the css canvas inside one is natural: bool in, the old out.
bool mesh_gpu_set_flip(bool on)
{
    const bool o = G.flip;
    G.flip = on;
    return o;
}
bool mesh_gpu_flipped(void) { return G.flip; }

static void target_begin(MeshTarget *t, f32 r, f32 g, f32 b, bool keep_color)
{
    if (!G.ok || !t || !t->gt) return;
    if (G.nsv >= SM_ARRAY_COUNT(G.sv)) {
        SDL_Log("mesh: targets nested too deep");
        return;
    }
    GfxPassDesc pd = target_pass(t, r, g, b, t->fl ? 0.0F : 1.0F);   // (a capture target: cleared to transparent, coverage 0)
    if (keep_color) pd.color_load = GFX_LOAD_LOAD;
    if (!gfx_gpu_pass_push(G.dev, &pd)) {
        SDL_Log("mesh: target pass could not begin");
        return;
    }
    G.sv[G.nsv].vp_valid = G.vp_valid, G.sv[G.nsv].sc_on = G.sc_on, G.sv[G.nsv].flip = G.flip;
    memcpy(G.sv[G.nsv].vp, G.vp, sizeof G.vp), memcpy(G.sv[G.nsv].sc, G.sc, sizeof G.sc);
    G.nsv++;
    G.flip = true;
    G.vp[0] = 0, G.vp[1] = 0, G.vp[2] = (s32)t->w, G.vp[3] = (s32)t->h;
    G.vp_valid = true, G.sc_on = false, G.dirty = true;
    t->prev_fbo = 1;
}

void mesh_gpu_target_begin(MeshTarget *t, f32 r, f32 g, f32 b) { target_begin(t, r, g, b, false); }
void mesh_gpu_target_begin_load(MeshTarget *t) { target_begin(t, 0.0F, 0.0F, 0.0F, true); }

void mesh_gpu_target_end(MeshTarget *t)
{
    if (!G.ok || !t || !t->prev_fbo) return;
    t->prev_fbo = 0;
    gfx_gpu_pass_pop(G.dev);
    G.nsv--;
    G.flip = G.sv[G.nsv].flip;
    G.vp_valid = G.sv[G.nsv].vp_valid, G.sc_on = G.sv[G.nsv].sc_on;
    memcpy(G.vp, G.sv[G.nsv].vp, sizeof G.vp), memcpy(G.sc, G.sv[G.nsv].sc, sizeof G.sc);
    G.dirty = true;
}

// ---------------------------------------------------------------------------------------------------------------------------
// 2D images

MeshImage *mesh_gpu_image_upload(const RmImage *im, bool filter, bool repeat)
{
    if (!G.ok || !im || !im->rgba || !im->w || !im->h) return NULL;
    MeshImage *m = calloc(1, sizeof *m);
    m->w = im->w, m->h = im->h, m->filter = filter, m->repeat = repeat;
    SDL_GPUTexture *t = tex_make(im->w, im->h, fmt_8(), SDL_GPU_TEXTURETYPE_2D, 1);
    if (t) tex_up(t, 0, 0, 0, im->w, im->h, 1, im->rgba, (size_t)im->w * im->h * 4);
    m->gt = t;
    return m;
}

void mesh_gpu_image_destroy(MeshImage *im)
{
    if (!im) return;
    if (im->gt && G.sdl) SDL_ReleaseGPUTexture(G.sdl, (SDL_GPUTexture *)im->gt);
    free(im);
}

MeshImage *mesh_gpu_image_update(MeshImage *im, const u8 *rgba, u32 w, u32 h)
{
    if (!G.ok || !rgba || !w || !h) return im;
    if (im && im->w == w && im->h == h) {
        tex_up((SDL_GPUTexture *)im->gt, 0, 0, 0, w, h, 1, rgba, (size_t)w * h * 4);
        return im;
    }
    mesh_gpu_image_destroy(im);
    RmImage ri = { 0 };
    ri.rgba = (u8 *)rgba;
    ri.w = w;
    ri.h = h;
    return mesh_gpu_image_upload(&ri, true, false);
}

void mesh_gpu_image_draw(const MeshImage *im, const f32 clip[4], const f32 uv[4], const f32 tint[4])
{
    if (!G.ok || !im || !im->gt || g_msh.suppress) return;
    SDL_GPURenderPass *rp = pass_now();
    SDL_GPUTextureFormat cf, df;
    if (!rp || !gfx_gpu_pass_formats(G.dev, &cf, &df)) return;
    GfxState s = gpu2d_state(cf, df, GFX_PRIM_TRIANGLES, G2D_ALPHA);
    // mesh_set_image_over_depth: depth 1 for every fragment, passing only where something drew (its depth is smaller), writing none
    const bool over = g_msh.image_over_depth && df != SDL_GPU_TEXTUREFORMAT_INVALID;
    if (over) s.depth_test = true, s.depth_write = false, s.depth_func = GFX_CMP_GREATER;
    SDL_GPUGraphicsPipeline *pl = gfx_pipeline_get(G.pc, G.img, NULL, &s);
    if (!pl) return;
    if (over) {
        u32 tw, th;
        if (pass_target_size(&tw, &th)) {
            apply_vs(rp);
            SDL_GPUViewport v = { 0, 0, (f32)tw, (f32)th, 1.0F, 1.0F };
            if (G.vp_valid) {
                v.x = (f32)G.vp[0], v.y = G.flip ? (f32)G.vp[1] : (f32)((s32)th - G.vp[1] - G.vp[3]);
                v.w = (f32)G.vp[2], v.h = (f32)G.vp[3];
            }
            SDL_SetGPUViewport(rp, &v);
        }
    }
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    gpu2d_set(&u, G.img, GFX_STAGE_VERTEX, "u_clip", clip, 16);
    gpu2d_set(&u, G.img, GFX_STAGE_VERTEX, "u_uvr", uv, 16);
    gpu2d_set(&u, G.img, GFX_STAGE_FRAGMENT, "u_tint", tint, 16);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    int slot = gfx_program_sampler(G.img, GFX_STAGE_FRAGMENT, "u_tex");
    if (slot >= 0) {
        SDL_GPUTextureSamplerBinding b = { (SDL_GPUTexture *)im->gt, sampler(im->filter, im->repeat ? RM_WRAP_REPEAT : RM_WRAP_CLAMP, im->repeat ? RM_WRAP_REPEAT : RM_WRAP_CLAMP) };
        SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &b, 1);
    }
    gpu2d_push(gfx_gpu_cmdbuf(G.dev), G.img, &u);
    SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    if (over) G.dirty = true, apply_vs(rp);   // (the viewport back to depth 0..1)
    if (drawlog_armed()) {
        char tx[32];
        SDL_snprintf(tx, sizeof tx, "%ux%u", (unsigned)im->w, (unsigned)im->h);
        drawlog_draw("img", 6, &s, tx, NULL);
    }
}

// ---------------------------------------------------------------------------------------------------------------------------
// drawing

static void log_state(const char *why, const GfxState *s, const StCtx *c)
{
    static int dbg = -1;
    if (dbg < 0) dbg = SDL_getenv("SM_MESH_DEBUG") != NULL;
    if (dbg)
        SDL_Log("mesh: %s: cf %d df %d dt %d dw %d fn %d cull %d front %d blend %d bf %d/%d bias %d (nodepth %d mirror %d behind %d flip %d tint %.2f cap %d)", why,
                (int)s->color_format, (int)s->depth_format, s->depth_test, s->depth_write, (int)s->depth_func, (int)s->cull, (int)s->front, s->blend,
                (int)s->src_color, (int)s->dst_color, s->depth_bias, c->no_depth, c->mirror, c->behind, c->flip, c->tint_a, c->capture);
}

// the view's uniforms into a program's blocks (mesh_gl.c's prog_use)
static void prog_view(MPG *m)
{
    if (m->view_gen == G.view_gen) return;
    m->view_gen = G.view_gen;
    const MeshView *v = G.view;
    put(m, U_vp, v->view_proj, 64);
    put(m, U_view, v->view, 64);
    put(m, U_light_dir, &v->light_dir.x, 12);
    put(m, U_light_col, v->light_col, 12);
    put(m, U_ambient, v->ambient, 12);
    put(m, U_tint, v->tint, 16);
    put(m, U_clipy, v->clip_below, 8);
    {   // the overlay: its light's direction into eye space with the view
        const MeshOverlay *o = &G.ovl;
        bool lit = o->add[0] > 0.0F || o->add[1] > 0.0F || o->add[2] > 0.0F || o->mul[0] > 0.0F || o->mul[1] > 0.0F || o->mul[2] > 0.0F;
        const f32 *mm = v->view;
        f32 d[3] = { mm[0] * o->dir.x + mm[4] * o->dir.y + mm[8] * o->dir.z, mm[1] * o->dir.x + mm[5] * o->dir.y + mm[9] * o->dir.z,
                     mm[2] * o->dir.x + mm[6] * o->dir.y + mm[10] * o->dir.z };
        f32 l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l > 0.0F) d[0] /= l, d[1] /= l, d[2] /= l;
        const f32 ova[4] = { o->add[0], o->add[1], o->add[2], lit ? 1.0F : 0.0F }, ovm[4] = { o->mul[0], o->mul[1], o->mul[2], o->linear >= 1.0F ? o->linear : 0.0F };
        put(m, U_ovc, o->col, 16);
        put(m, U_ova, ova, 16);
        put(m, U_ovm, ovm, 16);
        put(m, U_ovd, d, 12);
        put(m, U_ovi, o->ink, 16);
        const f32 ovh[4] = { o->hue[0], o->hue[1], 0.0F, 0.0F };
        put(m, U_ovh, ovh, 16);
    }
    {   // the lights and fog (mesh_gl.c's set_lights)
        f32 pos[MESH_MAX_LIGHTS * 4], col[MESH_MAX_LIGHTS * 4], dir[MESH_MAX_LIGHTS * 3], la[MESH_MAX_LIGHTS * 3], lk[MESH_MAX_LIGHTS * 3];
        u32 n = 0;
        Vec3 sdir = v->light_dir;
        f32 scol[3] = { v->light_col[0], v->light_col[1], v->light_col[2] };
        bool spec = false;
        for (u32 i = 0; i < v->nlights && i < MESH_MAX_LIGHTS; i++) {
            const MeshLight *l = &v->lights[i];
            if (l->specular && !spec && l->type == MESH_LIGHT_INFINITE) {
                sdir = l->pos;
                memcpy(scol, l->col, sizeof scol);
                spec = true;
            }
            if (!l->diffuse && !l->specular) continue;
            pos[n * 4 + 0] = l->pos.x, pos[n * 4 + 1] = l->pos.y, pos[n * 4 + 2] = l->pos.z;
            pos[n * 4 + 3] = l->type == MESH_LIGHT_INFINITE ? 0.0F : 1.0F;
            col[n * 4 + 0] = l->col[0], col[n * 4 + 1] = l->col[1], col[n * 4 + 2] = l->col[2];
            col[n * 4 + 3] = (f32)((l->diffuse ? 1 : 0) | (l->specular ? 2 : 0));
            dir[n * 3 + 0] = l->dir.x, dir[n * 3 + 1] = l->dir.y, dir[n * 3 + 2] = l->dir.z;
            for (int k = 0; k < 3; k++) la[n * 3 + k] = l->a[k], lk[n * 3 + k] = l->k[k];
            n++;
        }
        if (v->nlights && !spec) scol[0] = scol[1] = scol[2] = 0.0F;
        s32 nl = v->nlights ? (s32)n : 0;
        if (v->nlights && !n) {
            pos[0] = pos[1] = pos[2] = pos[3] = 0.0F;
            col[0] = col[1] = col[2] = col[3] = 0.0F;
            n = 1, nl = 1;
        }
        put_i(m, U_nl, nl);
        if (n) {
            put(m, U_lpos, pos, n * 16);
            put(m, U_lcol, col, n * 16);
            put_arr3(m, U_ldir, dir, n);
            put_arr3(m, U_la, la, n);
            put_arr3(m, U_lk, lk, n);
        }
        put(m, U_sdir, &sdir.x, 12);
        put(m, U_scol, scol, 12);
        const s32 fog[2] = { v->fog_type, v->fog_range ? 1 : 0 };
        put(m, U_fog, fog, 8);
        const f32 fp[2] = { v->fog_start, v->fog_end };
        put(m, U_fogp, fp, 8);
        put(m, U_fogc, v->fog_col, 12);
    }
    const s32 am[2] = { v->amb_mode, v->linear ? (v->game_light ? 2 : 1) : 0 };
    put(m, U_amode, am, 8);
    if (v->amb_mode) {
        put(m, U_asky, v->amb_sky, 12);
        put(m, U_agnd, v->amb_ground, 12);
        put(m, U_fsky, v->fres_sky, 12);
        put(m, U_fgnd, v->fres_ground, 12);
        put(m, U_sh, &v->sh[0][0], 48);
        put(m, U_srim, v->rim_scene, 16);
    }
    put(m, U_csc, v->char_shadow, 12);
    put(m, U_s4rg, v->s4_refl, 12);
    put(m, U_s4cube, &v->s4_cube[0][0], 96);
    put_i(m, U_glut, v->lut ? (v->hdr ? 2 : 1) : 0);
    {
        const f32 ib[3] = { v->ibl ? v->ibl_k[0] : 0.0F, v->ibl_k[1], v->ibl ? 1.0F : 0.0F };
        put(m, U_iblr, ib, 12);
    }
    put(m, U_bkd, v->bake_dir, 16);
    put(m, U_bkc, v->bake_col, 16);
    {
        const bool sh = v->shadow && g_msh.capture != MESH_CAPTURE_DEPTH;
        const f32 sp[4] = { v->shadow_p[0], v->shadow_p[1], v->shadow_p[2], sh ? v->shadow_p[3] : 0.0F };
        put(m, U_shm, v->shadow_m, 64);
        put(m, U_shp, sp, 16);
    }
    put(m, U_ufog, v->ufog, 16);
    put(m, U_skys, v->sky_sun, 16);
    put(m, U_skyc, v->sky_glow, 16);
    put(m, U_tproj, v->tex_proj, 64);
    put_i(m, U_cap, g_msh.capture);
    put(m, U_shd, g_msh.shed_p, MESH_SHED_N * 16);
    put(m, U_win, g_msh.win_p, MESH_WIN_N * 16);
    put(m, U_shx, g_msh.shx_p, MESH_SHED_SEGS * 16);
    {   // (the traced lines: the WIRE layers' alone)
        static const f32 kOff[MESH_WTR_N * 4];
        const bool on = g_msh.wtr_data && (g_msh.capture == MESH_CAPTURE_WIRE || g_msh.capture == MESH_CAPTURE_WIRE_XRAY);
        put(m, U_wtr, on ? g_msh.wtr_p : kOff, MESH_WTR_N * 16);
    }
    put_i(m, U_vbase, G.win_base);
    const MeshLook *lk = &g_msh.look;
    const bool lon = lk->on && !g_msh.capture;
    put_i(m, U_lon, lon ? 1 : 0);
    put_f(m, U_lkwr, lon ? lk->light[3] : 0.0F);
    if (lon) {
        put(m, U_lkg, lk->grade, 16);
        put(m, U_lkh, lk->grade2, 16);
        put(m, U_lkw, lk->wb, 12);
        put(m, U_lkl, lk->light, 16);
        put(m, U_lkr, lk->rim_col, 12);
        put(m, U_lku, lk->lut, 8);
    }
}

typedef struct DrawTex {
    SDL_GPUTexture *t[S_COUNT];
    SDL_GPUSampler *s[S_COUNT];
} DrawTex;

// Every slot below the stage's sampler count gets a texture: Vulkan's driver writes all of them into the draw's descriptor set (a NULL
// one crashed AMD's), where Metal ignores an unbound slot. The slots the optimiser left unused (gaps) and a used one with nothing to bind
// get the 1x1 white.
static void bind_all(SDL_GPURenderPass *rp, const MPG *m, const DrawTex *dt)
{
    for (int st = 0; st < GFX_STAGE_COUNT; st++) {
        const GfxStageInfo *si = &m->prog->info[st];
        u64 bound = 0;
        for (u32 i = 0; i < si->nsamplers; i++) {
            if (!si->samplers[i].used) continue;
            int k = m->sk[st][i];
            if (k < 0 || !dt->t[k]) continue;
            SDL_GPUTextureSamplerBinding b = { dt->t[k], dt->s[k] };
            if (st == GFX_STAGE_VERTEX) SDL_BindGPUVertexSamplers(rp, si->samplers[i].binding, &b, 1);
            else SDL_BindGPUFragmentSamplers(rp, si->samplers[i].binding, &b, 1);
            if (si->samplers[i].binding < 64) bound |= 1ull << si->samplers[i].binding;
        }
        for (u32 slot = 0; slot < si->num_samplers && slot < 64; slot++) {
            if (bound >> slot & 1) continue;
            SDL_GPUTextureSamplerBinding b = { G.white, sampler(false, RM_WRAP_CLAMP, RM_WRAP_CLAMP) };
            if (st == GFX_STAGE_VERTEX) SDL_BindGPUVertexSamplers(rp, slot, &b, 1);
            else SDL_BindGPUFragmentSamplers(rp, slot, &b, 1);
        }
    }
}

static SDL_GPUTexture *model_tex(const MeshGpu *g, s32 t)
{
    if (t < 0 || (u32)t >= g->ntex) return G.white;
    SDL_GPUTexture *x = g->x->tex_target[t] ? g->x->tex_target[t] : g->x->tex[t];
    return x ? x : G.white;
}

static void set_staged(MPG *m, const RmDraw *d)
{
    s32 sc[RM_STAGES * 4], sa[RM_STAGES * 4], so[RM_STAGES * 4];
    f32 sk[RM_STAGES * 4];
    u32 n = d->nstages > RM_STAGES ? RM_STAGES : d->nstages;
    for (u32 s = 0; s < n; s++) {
        const RmStage *st = &d->stage[s];
        for (int k = 0; k < 4; k++) {
            sc[s * 4 + k] = st->cin[k];
            sa[s * 4 + k] = st->ain[k];
            sk[s * 4 + k] = (f32)st->k[k] / 255.0F;
        }
        so[s * 4 + 0] = st->cop | (st->cbias << 2) | (st->cscale << 4) | (st->cclamp ? 64 : 0);
        so[s * 4 + 1] = st->aop | (st->abias << 2) | (st->ascale << 4) | (st->aclamp ? 64 : 0);
        so[s * 4 + 2] = st->map;
        so[s * 4 + 3] = st->tswap;
    }
    if (n) {
        put(m, U_sc, sc, n * 16);
        put(m, U_sa, sa, n * 16);
        put(m, U_so, so, n * 16);
        put(m, U_sk, sk, n * 16);
    }
    put_i(m, U_nst, (s32)n);
    put_i(m, U_chan, d->chan);
    const f32 amb[4] = { d->amb[0] / 255.0F, d->amb[1] / 255.0F, d->amb[2] / 255.0F, d->amb[3] / 255.0F };
    put(m, U_amb, amb, 16);
    put_f(m, U_shin, d->shininess);
    const s32 tg[4] = { d->texgen[0], d->texgen[1], d->texgen[2], d->texgen[3] };
    put(m, U_texgen, tg, 16);
    f32 tms[RM_MAPS * 4], tmt[RM_MAPS * 4];
    for (int k = 0; k < RM_MAPS; k++) {
        const f32 *mm = d->texmtx[k];
        tms[k * 4 + 0] = mm[0], tms[k * 4 + 1] = mm[1], tms[k * 4 + 2] = mm[2], tms[k * 4 + 3] = 0.0F;
        tmt[k * 4 + 0] = mm[3], tmt[k * 4 + 1] = mm[4], tmt[k * 4 + 2] = mm[5], tmt[k * 4 + 3] = 0.0F;
    }
    put(m, U_tms, tms, sizeof tms);
    put(m, U_tmt, tmt, sizeof tmt);
}

static void mesh_gpu_draw_impl(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v, const MeshInst *inst, u32 ninst);

void mesh_gpu_draw(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v)
{
    if (!G.ok || !g || !g->x || g_msh.suppress) return;
    const u64 t0 = SDL_GetTicksNS();
    mesh_gpu_draw_impl(g, parts, nparts, bones, nbones, v, NULL, 0);
    G.cpu_ns += SDL_GetTicksNS() - t0;
}

void mesh_gpu_draw_instanced(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v, const MeshInst *inst, u32 n)
{
    if (!G.ok || !g || !g->x || g_msh.suppress || !n) return;
    const u64 t0 = SDL_GetTicksNS();
    mesh_gpu_draw_impl(g, parts, nparts, bones, nbones, v, inst, n);
    G.cpu_ns += SDL_GetTicksNS() - t0;
}

#define WIN_NONE (-(1 << 30))   // (u_vbase's none: mesh_gl.c's vertex shader tests it as at or below -2^30)
// The triangles a draw call draws, as a span of the vertex buffer's triangles [lo, hi) (its draws' first and last, by the draw loop's own
// filter below: the opaque and translucent passes, mesh_set_draw_skip); false when it draws none.
static bool win_span(const MeshGpu *g, const u32 *parts, u32 nparts, const MeshView *v, u32 *lo, u32 *hi)
{
    u32 a = UINT32_MAX, b = 0;
    for (u32 pi = 0; pi < nparts; pi++) {
        if (parts[pi] >= g->np) continue;
        const RmPart *p = &g->p[parts[pi]];
        for (u32 k = 0; k < p->ndraws; k++) {
            const RmDraw *d = &g->d[p->first_draw + k];
            if (!d->count) continue;
            if (g_msh.skip_g == g && p->first_draw + k < g_msh.skip_n && g_msh.skip[p->first_draw + k]) continue;
            if (mesh_layer_skips(g_msh.layer_on, g_msh.layer, g_msh.nlayers, k)) continue;   // (mesh_set_part_layer)
            if (!v->no_depth) {
                const int dp = d->layer == 2 ? 1 : d->layer == 3 ? 0 : ((d->flags & RM_BLEND) || d->layer == 1) ? 2 : 0;
                if ((dp == 0 && v->xlu_only) || (dp >= 1 && v->opa_only)) continue;
            }
            a = SDL_min(a, d->first / 3u), b = SDL_max(b, (d->first + d->count + 2u) / 3u);
        }
    }
    if (a >= b) return false;
    *lo = a, *hi = b;
    return true;
}

static void mesh_gpu_draw_impl(MeshGpu *g, const u32 *parts, u32 nparts, const Mat43 *bones, u32 nbones, const MeshView *v, const MeshInst *inst, u32 ninst)
{
    SDL_GPURenderPass *rp = pass_now();
    SDL_GPUTextureFormat cf, df;
    if (!rp || !gfx_gpu_pass_formats(G.dev, &cf, &df)) {
        if (!G.warned_nopass) SDL_Log("mesh: mesh_draw with no render pass open; not drawn");
        G.warned_nopass = true;
        return;
    }
    if (df == SDL_GPU_TEXTUREFORMAT_INVALID && !G.warned_nodepth) {
        SDL_Log("mesh: the open pass has no depth attachment; meshes draw without depth testing");
        G.warned_nodepth = true;
    }
    progs_poll();
    if (nbones > RM_MAX_BONES) nbones = RM_MAX_BONES;
    if (nbones == 0) nbones = 1;
    if (bones) {   // this frame's texture of the same palette, else one from the pool, written
        u32 nf = nbones * 12, slot = TCACHE_SLOTS;
        u64 h = tcache_hash(&bones[0].m[0][0], nf, 0);
        SDL_GPUTexture *have = tcache_find(&bones[0].m[0][0], nf, 0, h, &slot);
        if (have) {
            G.bones_tex = have;
        } else {
            for (u32 b = 0; b < nbones; b++) {
                const f32(*m)[3] = bones[b].m;
                f32 *o = &G.bones[b * 12];
                for (int c = 0; c < 3; c++) {
                    o[c * 4 + 0] = m[0][c];
                    o[c * 4 + 1] = m[1][c];
                    o[c * 4 + 2] = m[2][c];
                    o[c * 4 + 3] = m[3][c];
                }
            }
            u32 rows = (nbones + BONE_ROW - 1) / BONE_ROW, c = 0;
            while ((1u << c) < rows) c++;
            G.bones_tex = pool_take(&G.bones_pool[c]);
            u32 full = nbones / BONE_ROW, rest = nbones % BONE_ROW;
            if (full) tex_up_table(G.bones_tex, 0, 0, 3 * BONE_ROW, full, G.bones, (size_t)full * BONE_ROW * 48);
            if (rest) tex_up_table(G.bones_tex, 0, full, 3 * rest, 1, &G.bones[full * BONE_ROW * 12], (size_t)rest * 48);
            if (slot < TCACHE_SLOTS) tcache_add(slot, &bones[0].m[0][0], nf, 0, h, G.bones_tex);
        }
    }
    // The region layer (mesh_set_capture): every region map bound, under the identity, whatever the caller set.
    if (g_msh.capture == MESH_CAPTURE_REGION) {
        static f32 ident[(RTAB_W / 2) * SK_XF];
        if (ident[0] == 0.0F)
            for (u32 r = 0; r < RTAB_W / 2; r++) sk_identity(ident + (size_t)r * SK_XF);
        g_msh.rc_xf = ident, g_msh.rc_n = RTAB_W / 2;
    }
    const bool rc = g_msh.rc_n > 0;
    SDL_GPUTexture *rtab = G.none_f;
    if (rc) {   // this call's region transforms: 2 texels a region
        u32 n = g_msh.rc_n, nf = 8 * n, slot = TCACHE_SLOTS;
        u64 h = tcache_hash(g_msh.rc_xf, nf, 1);
        SDL_GPUTexture *have = tcache_find(g_msh.rc_xf, nf, 1, h, &slot);
        if (have) {
            rtab = have;
        } else {
            rtab = pool_take(&G.rtab_pool);
            tex_up_table(rtab, 0, 0, 2 * n, 1, g_msh.rc_xf, (size_t)nf * 4);
            if (slot < TCACHE_SLOTS) tcache_add(slot, g_msh.rc_xf, nf, 1, h, rtab);
        }
    }
    const f32 *rc_xf = g_msh.rc_xf;
    u32 rc_n = g_msh.rc_n;
    g_msh.rc_n = 0, g_msh.rc_xf = NULL;
    G.ovl = g_msh.ovl_next;
    memset(&g_msh.ovl_next, 0, sizeof g_msh.ovl_next);
    G.view = v;
    G.view_gen++;
    {   // the wire-in (mesh_set_wire_in): this draw's anchor base, the next range since mesh_wire_in_restart (every pass makes the same calls in
        // the same order, so a call holds the same range in each; a range a call, not a model: a mirror match draws one model twice). The range
        // is the span of the triangles this call draws (win_span: its parts' draws that pass its opaque / translucent filter), not the model's
        // whole vertex buffer: a model drawn a part a call (Smash 4's palette groups, twice each for the opaque and translucent passes) once
        // took the whole model's count every call, 35-57x what it draws (WCU-SM4SH, 2026-12-22).
        G.win_base = WIN_NONE;
        const u32 lim = SDL_min(g_msh.win_lim, MESH_WIN_ANC_W * (u32)g_msh.win_p[10]);
        if (g_msh.win_p[3] > 0.0F && g_msh.win_anc) {
            u32 lo = 0, hi = 0;
            if (win_span(g, parts, nparts, v, &lo, &hi)) {
                const u32 nt = hi - lo;
                if (g_msh.win_next + nt <= lim) G.win_base = (s32)g_msh.win_next - (s32)lo;
                g_msh.win_next += nt;
            }
        }
    }
    SDL_GPUBufferBinding vb = { g->x->vb, 0 };
    if (!vb.buffer) return;
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    StCtx sc = { cf, df, v->no_depth, v->mirror, g_msh.depth_behind, G.flip, v->tint[3], g_msh.capture };
    const f32 ypol = G.flip ? -1.0F : 1.0F, dfdy = G.flip ? 1.0F : -1.0F;
    SDL_GPUCommandBuffer *cb = gfx_gpu_cmdbuf(G.dev);
    DrawTex dt;
    for (int i = 0; i < S_COUNT; i++) dt.t[i] = NULL, dt.s[i] = NULL;
    dt.t[S_BONES] = G.bones_tex, dt.s[S_BONES] = sampler(false, RM_WRAP_CLAMP, RM_WRAP_CLAMP);
    dt.t[S_RTAB] = rtab, dt.s[S_RTAB] = dt.s[S_BONES];
    dt.t[S_LUT] = v->lut && v->lut->gt ? (SDL_GPUTexture *)v->lut->gt : G.white3d, dt.s[S_LUT] = G.smp_lut;
    dt.t[S_IBL] = v->ibl && v->ibl->gt ? (SDL_GPUTexture *)v->ibl->gt : G.white, dt.s[S_IBL] = G.smp_lut;
    {   // the sun's shadow map (a float target; fetched, so a point sampler); an unused slot reads the white texel
        const bool sh = v->shadow && v->shadow->gt && g_msh.capture != MESH_CAPTURE_DEPTH;
        dt.t[S_SHADOW] = sh ? (SDL_GPUTexture *)mesh_gpu_target_native(v->shadow) : G.white;
        dt.s[S_SHADOW] = sampler(false, RM_WRAP_CLAMP, RM_WRAP_CLAMP);
    }
    {   // the wire-in's anchors (not while they are being drawn)
        const bool wa = g_msh.win_p[3] > 0.0F && g_msh.win_anc && g_msh.capture != MESH_CAPTURE_ANCHOR;
        dt.t[S_WANC] = wa ? (SDL_GPUTexture *)mesh_gpu_target_native(g_msh.win_anc) : G.white;
        dt.s[S_WANC] = sampler(false, RM_WRAP_CLAMP, RM_WRAP_CLAMP);
        const bool sa = g_msh.shed_anc && g_msh.shed_p[3] > 0.0F && g_msh.shed_p[19] > 0.5F;   // (off while the anchors are drawn: the shed is off then)
        dt.t[S_SANC] = sa ? (SDL_GPUTexture *)mesh_gpu_target_native(g_msh.shed_anc) : G.white;
        dt.s[S_SANC] = dt.s[S_WANC];
        const bool tr = g_msh.wtr_data && (g_msh.capture == MESH_CAPTURE_WIRE || g_msh.capture == MESH_CAPTURE_WIRE_XRAY);   // (the traced lines)
        dt.t[S_WTRD] = tr ? (SDL_GPUTexture *)mesh_gpu_target_native(g_msh.wtr_data) : G.white;
        dt.s[S_WTRD] = dt.s[S_WANC];
    }
    G.draw_calls++;
    for (int pass = v->no_depth ? 3 : 0; pass < 4; pass++) {
        if (pass == 3 && !v->no_depth) break;
        if ((pass == 0 && v->xlu_only) || (pass >= 1 && pass <= 2 && v->opa_only)) continue;
        for (u32 pi = 0; pi < nparts; pi++) {
            if (parts[pi] >= g->np) continue;
            const RmPart *p = &g->p[parts[pi]];
            for (u32 k = 0; k < p->ndraws; k++) {
                const RmDraw *d = &g->d[p->first_draw + k];
                int dp = d->layer == 2 ? 1 : d->layer == 3 ? 0 : ((d->flags & RM_BLEND) || d->layer == 1) ? 2 : 0;
                if ((pass < 3 && dp != pass) || !d->count) continue;
                if (g_msh.skip_g == g && p->first_draw + k < g_msh.skip_n && g_msh.skip[p->first_draw + k]) continue;   // (mesh_set_draw_skip)
                if (mesh_layer_skips(g_msh.layer_on, g_msh.layer, g_msh.nlayers, k)) continue;   // (mesh_set_part_layer)
                u32 fr = rc && g->dreg ? g->dreg[p->first_draw + k] : 0;
                RmDraw flat_d;
                s32 fsrc = RM_CSRC_NONE;
                if (fr && fr < rc_n) {
                    fsrc = rm_color_source(d);
                    if (fsrc != RM_CSRC_NONE && fsrc != RM_CSRC_VTX) {
                        flat_d = *d;
                        mesh_flat_recolor(&flat_d, fsrc, rc_xf + (size_t)fr * SK_XF);
                        d = &flat_d;
                    }
                } else {
                    fr = 0;
                }
                s32 rvc = fr && fsrc == RM_CSRC_VTX ? (s32)fr : 0;
                GfxState st;
                if (!mk_state(&st, d, &sc)) continue;
                const bool staged = (d->flags & RM_STAGED) != 0;
                const int nmaps = staged ? RM_MAPS : 2;
                int has = 0;
                for (int m = 0; m < RM_MAPS; m++) {
                    s32 t = m < nmaps ? d->tex[m] : -1;
                    dt.t[S_TEX0 + m] = m < nmaps ? model_tex(g, t) : G.white;
                    dt.s[S_TEX0 + m] = map_sampler(d, m);
                    if (m < nmaps && t >= 0) has |= 1 << m;
                    dt.t[S_RMAP0 + m] = G.zero_r8, dt.s[S_RMAP0 + m] = sampler(false, RM_WRAP_CLAMP, RM_WRAP_CLAMP);
                }
                s32 want = 0;
                for (int m = 0; rc && !fr && m < nmaps; m++) {
                    if (!rm_draw_map_uv(d, m) || (u32)d->tex[m] >= g->ntex || !g->x->rmap[d->tex[m]]) continue;
                    dt.t[S_RMAP0 + m] = g->x->rmap[d->tex[m]];
                    dt.s[S_RMAP0 + m] = sampler(false, d->wrap[m][0], d->wrap[m][1]);
                    want |= 1 << m;
                }
                dt.t[S_NTEX] = dt.t[S_PTEX] = G.white;
                dt.s[S_NTEX] = dt.s[S_PTEX] = sampler(true, RM_WRAP_REPEAT, RM_WRAP_REPEAT);
                if (d->flags & (RM_PIXEL | RM_WATER)) {
                    const u8 nu = d->nrm_uv < RM_MAPS ? d->nrm_uv : 0, pu = d->prm_uv < RM_MAPS ? d->prm_uv : 0;
                    dt.t[S_NTEX] = model_tex(g, d->nrm_tex), dt.s[S_NTEX] = map_sampler(d, nu);
                    dt.t[S_PTEX] = model_tex(g, d->prm_tex), dt.s[S_PTEX] = map_sampler(d, pu);
                }
                // the program: its own once its pipeline is built, else the shared one
                MPG *mp = G.uber;
                SDL_GPUGraphicsPipeline *pl = NULL;
                if (spec_on()) {
                    ProgKey key;
                    mesh_prog_key(&key, d, has, want);
                    PSlot *sl = prog_want(&key);
                    if (sl) {
                        if (slot_add_state(sl, &st)) {   // (a state nobody predicted: next run's manifest has it)
                            PState ps = pack_state(&st);
                            man_add(sl->hash, &ps);
                            G.nlate++;
                        }
                        if (sl->state == 2) {
                            pl = gfx_pipeline_peek(G.pc, sl->mp->prog, &G.lay, &st);
                            if (pl) mp = sl->mp;
                            else {
                                log_state("late state of a built program", &st, &sc);
                                gfx_pipeline_get(G.pc, sl->mp->prog, &G.lay, &st);   // (a state nobody asked ahead: logged, queued)
                            }
                        }
                    }
                }
                if (!pl) {
                    mp = G.uber;
                    pl = gfx_pipeline_peek(G.pc, mp->prog, &G.lay, &st);
                    if (!pl) {
                        log_state("shared program, state not built", &st, &sc);
                        pl = gfx_pipeline_get(G.pc, mp->prog, &G.lay, &st);
                    }
                    if (!pl) {
                        G.nskipped++;
                        continue;
                    }
                }
                prog_view(mp);
                put_f(mp, U_ypol, ypol);
                put_f(mp, U_dfdy, dfdy);
                put_i(mp, U_rvc, rvc);
                if (v->fog_type == MESH_FOG_S4) {   // the draw's own fog (mesh_set_draw_fog; mesh_gl.c), max 0 when none
                    const f32 *fo = g->dfog ? g->dfog[p->first_draw + k] : NULL;
                    const f32 s4f[4] = { fo ? fo[0] : 0.0F, fo ? fo[1] : 0.0F, fo ? fo[2] : 0.0F, fo && fo[7] > 0.0F ? fo[3] : 0.0F };
                    put(mp, U_s4f, s4f, 16);
                    if (fo) put(mp, U_fogc, fo + 4, 12);
                }
                if (g_msh.capture) {
                    put_i(mp, U_capo, mesh_draw_additive(d) ? 2 : (d->flags & RM_BLEND) ? 0 : 1);
                    put_i(mp, U_freg, g_msh.capture == MESH_CAPTURE_SLOT || g_msh.capture >= MESH_CAPTURE_WIRE ? (s32)g_msh.cap_tag : (s32)fr);
                    if (g_msh.capture >= MESH_CAPTURE_WIRE) put(mp, U_wd0, g_msh.wire_p, 16), put(mp, U_wd1, g_msh.wire_p + 4, 16), put(mp, U_wd2, g_msh.wire_p + 8, 16);
                }
                put_i(mp, U_has_tex, has);
                put_i(mp, U_flags, (s32)d->flags);
                put_i(mp, U_rc, want);
                if (d->flags & (RM_PIXEL | RM_WATER)) {
                    const s32 pm[2] = { d->nrm_tex >= 0 ? d->nrm_uv : -1, d->prm_tex >= 0 ? d->prm_uv : -1 };
                    put(mp, U_pmap, pm, 8);
                    put(mp, U_pbr, d->pbr, 16);
                    put(mp, U_rim, d->rim, 16);
                    put(mp, U_sss, d->sss, 16);
                    put(mp, U_sss2, d->sss2, 16);
                    const f32 fres[2] = { (f32)d->fres_pow / 16.0F, d->fres_pow ? 1.0F : 0.0F };
                    put(mp, U_fres, fres, 8);
                    put_i(mp, U_s4, d->s4);
                    if (d->s4) {
                        const f32 sp[4] = { d->env[0] * (2.0F / 255.0F), d->env[1] * (2.0F / 255.0F), d->env[2] * (2.0F / 255.0F), 0.0F };
                        const f32 rf[4] = { d->prim[0] * (4.0F / 255.0F), d->prim[1] * (4.0F / 255.0F), d->prim[2] * (4.0F / 255.0F), d->prim[3] * (4.0F / 255.0F) };
                        put(mp, U_s4spec, sp, 16);
                        put(mp, U_s4refl, rf, 16);
                    }
                }
                if (staged) {
                    set_staged(mp, d);
                } else {
                    const s32 c0c[4] = { d->cc[0].c[0], d->cc[0].c[1], d->cc[0].c[2], d->cc[0].c[3] };
                    const s32 c0a[4] = { d->cc[0].a[0], d->cc[0].a[1], d->cc[0].a[2], d->cc[0].a[3] };
                    const s32 c1c[4] = { d->cc[1].c[0], d->cc[1].c[1], d->cc[1].c[2], d->cc[1].c[3] };
                    const s32 c1a[4] = { d->cc[1].a[0], d->cc[1].a[1], d->cc[1].a[2], d->cc[1].a[3] };
                    put(mp, U_cc0c, c0c, 16);
                    put(mp, U_cc0a, c0a, 16);
                    put(mp, U_cc1c, c1c, 16);
                    put(mp, U_cc1a, c1a, 16);
                    if (d->flags & RM_TEXGEN) {   // (the N64 texgen's placing of the image: its tile's origin, RmDraw.texmtx[0])
                        const f32 *mm = d->texmtx[0];
                        const f32 ts[4] = { mm[0], mm[1], mm[2], (d->flags & RM_TEXGEN_LINEAR) ? 1.0F : 0.0F }, tt[4] = { mm[3], mm[4], mm[5], 0.0F };
                        put(mp, U_tms, ts, 16);
                        put(mp, U_tmt, tt, 16);
                    }
                    const f32 prim[4] = { d->prim[0] / 255.0F, d->prim[1] / 255.0F, d->prim[2] / 255.0F, d->prim[3] / 255.0F };
                    const f32 env[4] = { d->env[0] / 255.0F, d->env[1] / 255.0F, d->env[2] / 255.0F, d->env[3] / 255.0F };
                    put(mp, U_prim, prim, 16);
                    put(mp, U_env, env, 16);
                    put_f(mp, U_primlod, d->prim_lod);
                    const f32 dcol[4] = { d->lcol[0] / 255.0F, d->lcol[1] / 255.0F, d->lcol[2] / 255.0F, d->lcol[3] ? 1.0F : 0.0F };
                    put(mp, U_dcol, dcol, 16);
                    const f32 lamb[4] = { d->amb[0] / 255.0F, d->amb[1] / 255.0F, d->amb[2] / 255.0F, 1.0F };
                    put(mp, U_amb, lamb, 16);
                }
                put_f(mp, U_alpha_ref, d->alpha_ref);
                SDL_BindGPUGraphicsPipeline(rp, pl);
                bind_all(rp, mp, &dt);
                // instanced: the copies' transforms in chunks of MESH_INST_MAX, one instanced draw each (u_inst indexed by gl_InstanceIndex)
                for (u32 c0 = 0; c0 == 0 || c0 < ninst; c0 += MESH_INST_MAX) {
                    const u32 nc = ninst - c0 < MESH_INST_MAX ? ninst - c0 : MESH_INST_MAX;
                    put_i(mp, U_ninst, (s32)nc);
                    if (nc) put(mp, U_inst, inst + c0, nc * 48);
                    if (mp->prog->info[GFX_STAGE_VERTEX].num_uniform_buffers) SDL_PushGPUVertexUniformData(cb, 0, mp->blk[GFX_STAGE_VERTEX], mp->prog->info[GFX_STAGE_VERTEX].uniform_size);
                    if (mp->prog->info[GFX_STAGE_FRAGMENT].num_uniform_buffers) SDL_PushGPUFragmentUniformData(cb, 0, mp->blk[GFX_STAGE_FRAGMENT], mp->prog->info[GFX_STAGE_FRAGMENT].uniform_size);
                    SDL_DrawGPUPrimitives(rp, d->count, nc ? nc : 1, d->first, 0);
                    G.draws++;
                    if (!ninst) break;
                }
                if (drawlog_armed()) {   // (tools/gfxref/fddiff.py: flags, list, maps bound)
                    char lbl[64];
                    SDL_snprintf(lbl, sizeof lbl, "f%x.L%d.m%x.p%u", (unsigned)d->flags, (int)d->layer, (unsigned)has, (unsigned)parts[pi]);
                    drawlog_draw(v->no_depth ? "mesh2d" : "mesh", d->count, &st, NULL, lbl);
                }
            }
        }
    }
    G.view = NULL;
}

// ---------------------------------------------------------------------------------------------------------------------------
// programs ahead (mesh.h "programs ahead of their models"): the shader job's builds, made and released on a low-priority worker so the
// drivers' caches hold them (Metal's and the Vulkan / D3D12 drivers' own); the SPIR-V lands in the sm_cache as a match's would.

struct MeshWarm {
    SDL_AtomicInt state;   // 0 queued or running, 1 built, -1 failed
    f64 ms;
    ProgRec rec[MAX_WANT];
    u32 n;
    SDL_GPUTextureFormat cf[2];
    int ncf;
    SDL_GPUTextureFormat df;
};

u64 mesh_gpu_identity(void)
{
    u64 h = gfx_shader_chain_version();
    return sm_cache_mix_str(h, G.dev ? gfx_gpu_renderer_string(G.dev) : "");
}

bool mesh_gpu_have(const MeshProgRec *r)
{
    const ProgKey *k = &((const ProgRec *)(const void *)r->b)->key;
    const u64 h = mesh_prog_hash(k);
    for (u32 i = 0; G.slot && i < PROG_SLOTS; i++) {
        const PSlot *sl = &G.slot[(u32)(h + i) & (PROG_SLOTS - 1)];
        if (!sl->used) return false;
        if (sl->hash == h && !memcmp(&sl->key, k, sizeof *k)) return true;
    }
    return false;
}

static SDL_AtomicInt s_warm_pipes;
u32 mesh_gpu_warm_pipelines(void) { return (u32)SDL_GetAtomicInt(&s_warm_pipes); }

static void warm_run(void *arg)
{
    MeshWarm *w = arg;
    const u64 t0 = SDL_GetTicksNS();
    bool ok = false;
    if (!SDL_GetAtomicInt(&s_warm_cancel) && !gfx_gpu_is_lost()) {
        char *hdr = mesh_spec_header(&w->rec[0].key);
        char *def = hdr ? malloc(strlen(hdr) + 64) : NULL;
        GfxProgram *p = NULL;
        if (def) {
            snprintf(def, strlen(hdr) + 64, "#define SM_GL_CLIP 1\n%s", hdr);
            char what[GFX_SHADER_NAME];
            snprintf(what, sizeof what, "mesh %08x (ahead)", (u32)mesh_prog_hash(&w->rec[0].key));
            GfxShaderDesc d = { mesh_glsl_src(), def, what, GFX_OPT_DEFAULT };
            ok = gfx_shader_compile(G.sdl, &d, &p);
        }
        free(hdr), free(def);
        // the states a match draws its records in (mesh_gpu_programs_want's views): each made once and released
        PState done[MAX_WANT * 6];
        u32 nd = 0;
        for (u32 i = 0; ok && i < w->n && !SDL_GetAtomicInt(&s_warm_cancel); i++) {
            RmDraw d;
            mesh_progrec_draw(&w->rec[i], &d);
            for (int f = 0; f < w->ncf; f++)
                for (int ctx = 0; ctx < 3; ctx++) {
                    StCtx c = { w->cf[f], w->df, ctx == 1, false, ctx == 2, false, ctx == 2 ? 0.7F : 1.0F, 0 };
                    GfxState st;
                    if (!mk_state(&st, &d, &c)) continue;
                    PState ps = pack_state(&st);
                    bool seen = false;
                    for (u32 k = 0; k < nd && !seen; k++) seen = !memcmp(&done[k], &ps, sizeof ps);
                    if (seen || nd >= MAX_WANT * 6) continue;
                    done[nd++] = ps;
                    if (gfx_pipeline_build_once(G.sdl, p, &G.lay, &st, NULL)) SDL_AddAtomicInt(&s_warm_pipes, 1);
                }
        }
        if (p) gfx_program_destroy(G.sdl, p);
    }
    w->ms = (f64)(SDL_GetTicksNS() - t0) * 1e-6;
    SDL_SetAtomicInt(&w->state, ok ? 1 : -1);
    SDL_AddAtomicInt(&s_warm_live, -1);
}

MeshWarm *mesh_gpu_warm(const MeshProgRec *recs, u32 n)
{
    if (!G.ok || !spec_on() || !n) return NULL;
    MeshWarm *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    for (u32 i = 0; i < n && w->n < MAX_WANT; i++) memcpy(&w->rec[w->n++], recs[i].b, sizeof(ProgRec));
    w->cf[0] = gfx_gpu_screen_format(G.dev), w->cf[1] = fmt_8();
    w->ncf = w->cf[0] == w->cf[1] ? 1 : 2;
    w->df = gfx_gpu_depth_format();
    SDL_AddAtomicInt(&s_warm_live, 1);
    gfx_work_submit_low(warm_run, w);
    return w;
}

int mesh_gpu_warm_poll(MeshWarm *w, f64 *ms)
{
    if (!w) return -1;
    int s = SDL_GetAtomicInt(&w->state);
    if (!s) return 0;
    if (ms) *ms = w->ms;
    free(w);
    return s;
}

#endif   // SM_GPU
