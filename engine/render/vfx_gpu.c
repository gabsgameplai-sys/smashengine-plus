// vfx_gpu.c — the visual effects' pass, SDL_GPU half (see vfx_gpu.h; vfx_gl.c is the GL one).
//
// Pipelines. One program per fragment variant (0 plain, 1 mask, 2 FB, 3 EFT, 4 TEV: VFX_SPEC makes u_fb / u_mask constants, so the plain program
// reads one texture) x 3 blends (alpha, add, subtract) x depth modes (0 no test, 1 test, 2 test + write; only mode 0 exists in a
// pass without a depth attachment) x the colour formats a pass may have (the screen's, plus RGBA8 for a canvas when the swapchain is
// BGRA). All are built synchronously at init; a frame only looks up (a miss skips the op and is counted).
// GL semantics kept: ZWRITE without ZTEST writes nothing (GL's depth buffer is not written with the test disabled); FB and MASK are
// never set together by an adapter (brawl_ptcl.c), so the FB program also serves an op with both flags and ignores the mask.
#ifdef SM_GPU
#include "vfx_gpu.h"
#include "drawlog.h"

#include <stdlib.h>
#include <string.h>

#include "gfx_gpu2d.h"
#include "vfx_glsl.h"

bool mesh_gpu_flipped(void);                     // (mesh_gpu.c) the meshes draw upside down (a pushed mesh target)
void mesh_gpu_apply_vs(SDL_GPURenderPass *rp);   // (mesh_priv.h) the models' viewport and scissor on the pass: a draw into a sub-rectangle is cut to it

enum { PROG_PLAIN, PROG_MASK, PROG_FB, PROG_EFT, PROG_TEV, PROG_COUNT };
enum { WRAP_CLAMP, WRAP_REPEAT, WRAP_MIRROR };

typedef struct TexEntry {
    SDL_GPUTexture *tex;
    u16 w, h;
    u8 *pending;     // RGBA8 not uploaded yet (the frame's upload budget was spent)
    bool used;
} TexEntry;

static struct {
    bool ok;
    GfxDevice *dev;
    GfxProgram *prog[PROG_COUNT];
    GfxVertexLayout lay;
    SDL_GPUSampler *smp[2][3][3];   // [nearest=0 / linear=1][wrap s][wrap t]
    SDL_GPUTexture *white, *black;
    TexEntry *tex;
    u32 ntex, captex;
    u32 *freelist;
    u32 nfree, capfree;
    SDL_GPUTexture *fb;
    u32 fbw, fbh;
    SDL_GPUTextureFormat fbfmt;
    SDL_GPUTexture *dcopy;   // the depth copy soft particles read (VfxState.soft)
    u32 dw, dh;
    bool soft_ok;            // this draw's copy was made: soft ops fade (else they draw hard)
    f32 soft_z[2];           // the view's projection z row (VfxView.proj[5], [6])
    u32 variants;
    VfxGpuStats st;
    VfxGpuModels models;
    bool has_models;
    bool warned_nopass, warned_fb, warned_model, warned_tex;
} s_v;

// ---- pipelines ---------------------------------------------------------------------------------------

static GfxState vstate(SDL_GPUTextureFormat color, SDL_GPUTextureFormat depth, int blend, int dmode)
{
    GfxState s = gfx_state_default(color);
    s.prim = GFX_PRIM_TRIANGLES;
    s.depth_format = depth;
    s.cull = GFX_CULL_NONE;
    s.blend = true;
    s.src_alpha = GFX_BF_ZERO, s.dst_alpha = GFX_BF_ONE;
    s.color_op = s.alpha_op = GFX_BO_ADD;
    if (blend == VFX_BLEND_SUB || blend == VFX_BLEND_SUBA) {
        s.color_op = s.alpha_op = GFX_BO_REVERSE_SUBTRACT;   // dst - src (SUBA: - src x alpha)
        s.src_color = blend == VFX_BLEND_SUBA ? GFX_BF_SRC_ALPHA : GFX_BF_ONE, s.dst_color = GFX_BF_ONE;
    } else if (blend == VFX_BLEND_ADD) {
        s.src_color = GFX_BF_SRC_ALPHA, s.dst_color = GFX_BF_ONE;
    } else {
        s.src_color = GFX_BF_SRC_ALPHA, s.dst_color = GFX_BF_ONE_MINUS_SRC_ALPHA;
    }
    if (depth != SDL_GPU_TEXTUREFORMAT_INVALID && dmode >= 1) {
        s.depth_test = true;
        s.depth_func = GFX_CMP_LEQUAL;
        s.depth_write = dmode == 2;
    }
    return s;
}

static int prog_of(const VfxState *st)
{
    if (st->prog == VFX_PROG_EFT) return PROG_EFT;
    if (st->prog == VFX_PROG_TEV) return PROG_TEV;
    return (st->flags & VFX_FB) ? PROG_FB : (st->flags & VFX_MASK) ? PROG_MASK : PROG_PLAIN;
}

static bool make_programs(GfxDevice *dev)
{
    static const char *const defs[PROG_COUNT] = {
        "#define VFX_SPEC 1\n#define VFX_SPEC_FB 0\n#define VFX_SPEC_MASK 0\n#define VFX_SPEC_EFT 0\n#define VFX_SPEC_TEV 0\n",
        "#define VFX_SPEC 1\n#define VFX_SPEC_FB 0\n#define VFX_SPEC_MASK 1\n#define VFX_SPEC_EFT 0\n#define VFX_SPEC_TEV 0\n",
        "#define VFX_SPEC 1\n#define VFX_SPEC_FB 1\n#define VFX_SPEC_MASK 0\n#define VFX_SPEC_EFT 0\n#define VFX_SPEC_TEV 0\n",
        "#define VFX_SPEC 1\n#define VFX_SPEC_FB 0\n#define VFX_SPEC_MASK 0\n#define VFX_SPEC_EFT 1\n#define VFX_SPEC_TEV 0\n",
        "#define VFX_SPEC 1\n#define VFX_SPEC_FB 0\n#define VFX_SPEC_MASK 0\n#define VFX_SPEC_EFT 0\n#define VFX_SPEC_TEV 1\n",
    };
    static const char *const names[PROG_COUNT] = { "vfx", "vfx_mask", "vfx_fb", "vfx_eft", "vfx_tev" };
    for (int i = 0; i < PROG_COUNT; i++)
        if (!gpu2d_compile_defs(dev, vfx_glsl, defs[i], names[i], &s_v.prog[i])) return false;
    return true;
}

static void make_layout(void)
{
    GfxVertexLayout *l = &s_v.lay;
    memset(l, 0, sizeof *l);
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(VfxVert);
    l->nattrs = 8;
#define ATTR(i, loc, member, fmt) l->attr[i].location = loc, l->attr[i].buffer = 0, l->attr[i].offset = (u32)offsetof(VfxVert, member), l->attr[i].format = fmt
    ATTR(0, 0, pos, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3);
    ATTR(1, 1, uv, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2);
    ATTR(2, 2, prim, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    ATTR(3, 3, env, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    ATTR(4, 4, uv2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2);
    ATTR(5, 5, uv3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2);
    ATTR(6, 6, prim2, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    ATTR(7, 7, env2, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
#undef ATTR
}

static void warm(GfxDevice *dev)
{
    GfxPipelineCache *pc = gfx_gpu_pipelines(dev);
    // the screen's format, and RGBA8 (a canvas, a target) when the swapchain is not
    const SDL_GPUTextureFormat fmts[2] = { gfx_gpu_screen_format(dev), SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM };
    for (int f = 0; f < 2; f++) {
        if (f && fmts[1] == fmts[0]) break;
        for (int p = 0; p < PROG_COUNT; p++)
            for (int b = 0; b < 3; b++)
                for (int d = 0; d < 4; d++) {   // d 0: no depth attachment; 1..3: attached, mode d - 1
                    GfxState s = vstate(fmts[f], d ? gfx_gpu_depth_format() : SDL_GPU_TEXTUREFORMAT_INVALID, b, d ? d - 1 : 0);
                    if (gfx_pipeline_get_sync(pc, s_v.prog[p], &s_v.lay, &s)) s_v.variants++;
                }
    }
}

// ---- samplers and dummy textures ------------------------------------------------------------------------

static SDL_GPUSamplerAddressMode addr_mode(int w)
{
    return w == WRAP_REPEAT ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : w == WRAP_MIRROR ? SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
}

static bool make_samplers(GfxDevice *dev)
{
    SDL_GPUDevice *d = gfx_gpu_device(dev);
    for (int l = 0; l < 2; l++)
        for (int ws = 0; ws < 3; ws++)
            for (int wt = 0; wt < 3; wt++) {
                SDL_GPUSamplerCreateInfo si;
                SDL_zero(si);
                si.min_filter = si.mag_filter = l ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
                si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
                si.address_mode_u = addr_mode(ws);
                si.address_mode_v = addr_mode(wt);
                si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
                si.max_lod = 0.0F;
                s_v.smp[l][ws][wt] = SDL_CreateGPUSampler(d, &si);
                if (!s_v.smp[l][ws][wt]) return false;
            }
    return true;
}

static SDL_GPUTexture *make_tex(GfxDevice *dev, u32 w, u32 h, SDL_GPUTextureFormat fmt)
{
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = fmt;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = w, ci.height = h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(gfx_gpu_device(dev), &ci);
    if (!t) SDL_Log("vfx: texture %ux%u: %s", w, h, SDL_GetError());
    return t;
}

static SDL_GPUTexture *make_solid(GfxDevice *dev, u8 r, u8 g, u8 b, u8 a)
{
    SDL_GPUTexture *t = make_tex(dev, 1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    if (!t) return NULL;
    const u8 px[4] = { r, g, b, a };
    SDL_GPUTextureRegion rg;
    SDL_zero(rg);
    rg.texture = t, rg.w = 1, rg.h = 1, rg.d = 1;
    if (!gfx_gpu_upload_texture_now(dev, &rg, px, 4)) {
        SDL_ReleaseGPUTexture(gfx_gpu_device(dev), t);
        return NULL;
    }
    return t;
}

bool vfx_gpu_init(void)
{
    if (s_v.ok) return true;
    if (gfx_backend_is_gl()) return false;
    GfxDevice *dev = gfx_gpu_current();
    if (!dev) return false;
    s_v.dev = dev;
    if (!make_programs(dev) || !make_samplers(dev)) goto fail;
    s_v.white = make_solid(dev, 255, 255, 255, 255);
    s_v.black = make_solid(dev, 0, 0, 0, 255);   // (what an unbound GL texture unit samples)
    if (!s_v.white || !s_v.black) goto fail;
    make_layout();
    warm(dev);
    SDL_Log("vfx: gpu backend: %u pipelines built (%d programs x 3 blends x 4 depth states x %s)", s_v.variants, (int)PROG_COUNT,
            gfx_gpu_screen_format(dev) == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM ? "1 colour format" : "2 colour formats");
    s_v.ok = true;
    return true;
fail:
    SDL_Log("vfx: gpu backend failed to initialise");
    vfx_gpu_shutdown();
    return false;
}

void vfx_gpu_shutdown(void)
{
    GfxDevice *dev = s_v.dev;
    if (dev) {
        SDL_GPUDevice *d = gfx_gpu_device(dev);
        // the workers' pipeline builds finish first (at most 5 s): they hold the programs' shaders (an effect drawn for the first
        // time on the last frame, a screenshot's, quit at once: releasing the shaders under the build crashed in Metal's pipeline setup)
        GfxPipelineCache *pc = gfx_gpu_pipelines(dev);
        for (u32 ms = 0; pc && gfx_pipeline_cache_pending(pc) && ms < 5000; ms++) SDL_Delay(1);
        for (u32 i = 0; i < s_v.ntex; i++) {
            if (s_v.tex[i].tex) SDL_ReleaseGPUTexture(d, s_v.tex[i].tex);
            free(s_v.tex[i].pending);
        }
        for (int l = 0; l < 2; l++)
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++)
                    if (s_v.smp[l][a][b]) SDL_ReleaseGPUSampler(d, s_v.smp[l][a][b]);
        if (s_v.white) SDL_ReleaseGPUTexture(d, s_v.white);
        if (s_v.black) SDL_ReleaseGPUTexture(d, s_v.black);
        if (s_v.fb) SDL_ReleaseGPUTexture(d, s_v.fb);
        if (s_v.dcopy) SDL_ReleaseGPUTexture(d, s_v.dcopy);
        for (int i = 0; i < PROG_COUNT; i++)
            if (s_v.prog[i]) gfx_program_destroy(d, s_v.prog[i]);
    }
    free(s_v.tex);
    free(s_v.freelist);
    memset(&s_v, 0, sizeof s_v);
}

// ---- VfxGpu: textures ------------------------------------------------------------------------------------

static bool upload(const TexEntry *e, const u8 *rgba, bool now)
{
    SDL_GPUTextureRegion rg;
    SDL_zero(rg);
    rg.texture = e->tex, rg.w = e->w, rg.h = e->h, rg.d = 1;
    size_t n = (size_t)e->w * e->h * 4;
    return now ? gfx_gpu_upload_texture_now(s_v.dev, &rg, rgba, n) : gfx_gpu_upload_texture(s_v.dev, &rg, rgba, n);
}

static void push_free(u32 id)
{
    if (s_v.nfree == s_v.capfree) {
        s_v.capfree = s_v.capfree ? s_v.capfree * 2 : 64;
        s_v.freelist = realloc(s_v.freelist, s_v.capfree * sizeof(u32));
    }
    s_v.freelist[s_v.nfree++] = id;
}

static u32 tex_create(void *user, const u8 *rgba, u16 w, u16 h, bool mips)
{
    (void)user, (void)mips;
    if (!s_v.ok || !w || !h) return 0;
    u32 id;
    if (s_v.nfree) {
        id = s_v.freelist[--s_v.nfree];
    } else {
        if (s_v.ntex == s_v.captex) {
            s_v.captex = s_v.captex ? s_v.captex * 2 : 256;
            s_v.tex = realloc(s_v.tex, s_v.captex * sizeof *s_v.tex);
        }
        id = s_v.ntex++;
    }
    TexEntry *e = &s_v.tex[id];
    memset(e, 0, sizeof *e);
    e->tex = make_tex(s_v.dev, w, h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    e->w = w, e->h = h;
    if (!e->tex) {
        push_free(id);
        return 0;
    }
    e->used = true;
    if (!upload(e, rgba, false)) {
        if (gfx_gpu_pass(s_v.dev)) {   // inside a pass the one-shot path can't record: keep the pixels, upload through the ring next draw
            e->pending = malloc((size_t)w * h * 4);
            if (e->pending) memcpy(e->pending, rgba, (size_t)w * h * 4);
        } else if (!upload(e, rgba, true)) {
            SDL_ReleaseGPUTexture(gfx_gpu_device(s_v.dev), e->tex);
            memset(e, 0, sizeof *e);
            push_free(id);
            return 0;
        }
    }
    return id + 1;
}

static void tex_destroy(void *user, u32 tex)
{
    (void)user;
    if (!s_v.ok || !tex || tex > s_v.ntex || !s_v.tex[tex - 1].used) return;
    TexEntry *e = &s_v.tex[tex - 1];
    if (e->tex) gfx_gpu_upload_forget(s_v.dev, e->tex), SDL_ReleaseGPUTexture(gfx_gpu_device(s_v.dev), e->tex);   // (SDL keeps it alive for commands in flight; a copy not yet recorded is dropped)
    free(e->pending);
    memset(e, 0, sizeof *e);
    push_free(tex - 1);
}

// Textures created inside a pass whose upload didn't fit the frame's budget: retried at the start of a draw.
static void pump_pending(void)
{
    for (u32 i = 0; i < s_v.ntex; i++) {
        TexEntry *e = &s_v.tex[i];
        if (!e->pending) continue;
        if (upload(e, e->pending, false)) {
            free(e->pending);
            e->pending = NULL;
        } else if (gfx_gpu_upload_remaining(s_v.dev) < 64u) {
            break;
        }
    }
}

// The texture of a handle: 0 -> `dflt`; NULL when unknown or not uploaded yet.
static SDL_GPUTexture *tex_of(u32 h, SDL_GPUTexture *dflt)
{
    if (!h) return dflt;
    if (h > s_v.ntex) return NULL;
    const TexEntry *e = &s_v.tex[h - 1];
    return e->used && !e->pending ? e->tex : NULL;
}

// ---- models: the mesh renderer's hooks ---------------------------------------------------------------------

static void *model_create(void *u, const RmModel *rm) { return s_v.models.create ? s_v.models.create(s_v.models.user, rm) : NULL; }
static void model_destroy(void *u, void *m) { if (s_v.models.destroy) s_v.models.destroy(s_v.models.user, m); }
static void model_warm(void *u, const RmModel *rm) { if (s_v.models.warm) s_v.models.warm(s_v.models.user, rm); }
static void model_part_material(void *u, void *m, u32 part, const RmDraw *t) { if (s_v.models.part_material) s_v.models.part_material(s_v.models.user, m, part, t); }

void vfx_gpu_set_models(const VfxGpuModels *m)
{
    if (m) s_v.models = *m, s_v.has_models = true;
    else memset(&s_v.models, 0, sizeof s_v.models), s_v.has_models = false;
}

VfxGpu vfx_gpu_gpu(void)
{
    VfxGpu g = { NULL, tex_create, tex_destroy, NULL, NULL, NULL, NULL };
    if (s_v.has_models && s_v.models.create) g.model_create = model_create, g.model_destroy = model_destroy;
    if (s_v.has_models && s_v.models.warm) g.model_warm = model_warm;
    if (s_v.has_models && s_v.models.part_material) g.model_part_material = model_part_material;
    return g;
}

u32 vfx_gpu_variant_count(void) { return s_v.variants; }
VfxGpuStats vfx_gpu_stats(void) { return s_v.st; }

// ---- drawing -----------------------------------------------------------------------------------------------

static SDL_GPUSampler *smp_for(bool nearest, int ws, int wt) { return s_v.smp[nearest ? 0 : 1][ws][wt]; }

// A copy of the open pass's target in the viewport's pixels (what the game's "FB" particles read: its XFB copy). Ends and resumes the pass.
static bool fb_copy(GfxDevice *dev, GfxTarget *t, u32 w, u32 h)
{
    if (t == gfx_screen_target(dev) && !gfx_gpu_screen_readable(dev)) return false;
    SDL_GPUTextureFormat fmt = gfx_gpu_target_format(t);
    if (t == gfx_screen_target(dev)) fmt = gfx_gpu_screen_format(dev);
    if (!s_v.fb || s_v.fbw != w || s_v.fbh != h || s_v.fbfmt != fmt) {
        if (s_v.fb) SDL_ReleaseGPUTexture(gfx_gpu_device(dev), s_v.fb);
        s_v.fb = make_tex(dev, w, h, fmt);
        s_v.fbw = w, s_v.fbh = h, s_v.fbfmt = fmt;
        if (!s_v.fb) return false;
    }
    if (!gfx_gpu_copy_texture(dev, gfx_gpu_target_texture(t), s_v.fb, w, h)) return false;
    s_v.st.fb_copies++;
    return true;
}

// The target's depth so far into s_v.dcopy (a soft particle's: VfxState.soft). False when the target has no depth.
static bool depth_copy(GfxDevice *dev, GfxTarget *t, u32 w, u32 h)
{
    SDL_GPUTexture *dep = t ? gfx_gpu_target_depth(t) : NULL;
    if (!dep || !w || !h) return false;
    if (!s_v.dcopy || s_v.dw != w || s_v.dh != h) {
        if (s_v.dcopy) SDL_ReleaseGPUTexture(gfx_gpu_device(dev), s_v.dcopy);
        s_v.dcopy = make_tex(dev, w, h, gfx_gpu_depth_format());
        s_v.dw = w, s_v.dh = h;
        if (!s_v.dcopy) return false;
    }
    if (!gfx_gpu_copy_texture(dev, dep, s_v.dcopy, w, h)) return false;
    s_v.st.depth_copies++;
    return true;
}

// A model op's MeshView: the neutral light, or its game's fighter lights (VFX_MODEL_FIGHTER_LIGHT), with the camera.
static void model_view(MeshView *m, const MeshView *const *fighter_lights, const VfxOp *o, const VfxView *v)
{
    const MeshView *light = fighter_lights && o && (o->mflags & VFX_MODEL_FIGHTER_LIGHT) && o->game < VFX_LIGHT_GAMES
                                ? fighter_lights[o->game]
                                : NULL;
    if (light) *m = *light;
    else {
        memset(m, 0, sizeof *m);
        m->light_dir = (Vec3){ 0.0F, 0.5F, 0.866F };
        m->light_col[0] = m->light_col[1] = m->light_col[2] = 0.7F;
        m->ambient[0] = m->ambient[1] = m->ambient[2] = 0.5F;
    }
    memcpy(m->view_proj, v->view_proj, sizeof m->view_proj);
    // mesh.h wants the view as a GL matrix: rows of v->view in column-major
    f32 view[16] = { v->view[0][0], v->view[1][0], v->view[2][0], 0, v->view[0][1], v->view[1][1], v->view[2][1], 0,
                     v->view[0][2], v->view[1][2], v->view[2][2], 0, v->view[0][3], v->view[1][3], v->view[2][3], 1 };
    memcpy(m->view, view, sizeof view);
    m->no_depth = m->xlu_only = m->opa_only = false;
}

// One run of triangles under a state. `lin`: 0 the colour as it is (display-encoded), 1 decoded (a linear-light run), 2 / 3 the scene's copy written
// back decoded / encoded (lin_convert). False when no pass is open, or a conversion could not draw.
static bool draw_op(GfxDevice *dev, const VfxState *st, const SDL_GPUBufferBinding *vb, u32 first, u32 count, const f32 *vp, u32 tw, u32 th, s32 lin)
{
    const bool eft = st->prog == VFX_PROG_EFT, tev = st->prog == VFX_PROG_TEV;
    const bool fb = !eft && !tev && (st->flags & VFX_FB) != 0, mask = !eft && !tev && !fb && (st->flags & VFX_MASK) != 0;
    SDL_GPUTexture *t0 = tex_of(st->tex, s_v.white);
    SDL_GPUTexture *t1 = lin >= 2 ? s_v.white : (fb || mask || (eft && ((st->eft & EFT_T1) || (st->eft2 & EFT2_SLICE_MIX)))) ? tex_of(st->tex2, s_v.black) : tev ? tex_of(st->tex2, s_v.white) : s_v.black;
    SDL_GPUTexture *t2 = (fb || (eft && (st->eft & EFT_T2))) ? tex_of(st->tex3, s_v.black) : s_v.black;
    if (!t0 || !t1 || !t2) {
        s_v.st.skip_texture++;
        if (!s_v.warned_tex) SDL_Log("vfx: an op with a texture not uploaded yet is skipped");
        s_v.warned_tex = true;
        return true;
    }
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUTextureFormat cf, df;
    if (!rp || !gfx_gpu_pass_formats(dev, &cf, &df)) return false;
    int dmode = df == SDL_GPU_TEXTUREFORMAT_INVALID || !(st->flags & VFX_ZTEST) ? 0 : (st->flags & VFX_ZWRITE) ? 2 : 1;
    GfxState gs = vstate(cf, df, st->blend, dmode);
    const GfxProgram *p = s_v.prog[prog_of(st)];
    // (a conversion's pipeline is built at once: half a conversion would leave the scene decoded)
    SDL_GPUGraphicsPipeline *pl = lin >= 2 ? gfx_pipeline_get_sync(gfx_gpu_pipelines(dev), p, &s_v.lay, &gs) : gfx_pipeline_get(gfx_gpu_pipelines(dev), p, &s_v.lay, &gs);
    if (!pl) {
        s_v.st.skip_pipeline++;
        return lin < 2;
    }
    // samplers: the colour texture as the op's flags wrap it; the mask / warp as the GL path binds them (clamp, repeat with
    // VFX_REPEAT, a mask mirrors as the colour does: Samus's Charge Shot ball is a mirrored quarter)
    const bool nearest = (st->flags & VFX_NEAREST) != 0;
    const int w0s = (st->wrap0 & 16) ? (st->wrap0 & 3) % 3 : (st->flags & VFX_REPEAT) ? WRAP_REPEAT : (st->flags & VFX_MIRROR_S) ? WRAP_MIRROR : WRAP_CLAMP;   // (VfxState.wrap0: the sampler's own)
    const int w0t = (st->wrap0 & 16) ? ((st->wrap0 >> 2) & 3) % 3 : (st->flags & VFX_REPEAT) ? WRAP_REPEAT : (st->flags & VFX_MIRROR_T) ? WRAP_MIRROR : WRAP_CLAMP;
    int w1s = (st->flags & VFX_REPEAT) ? WRAP_REPEAT : WRAP_CLAMP, w1t = w1s;
    if (mask && !(st->flags & VFX_REPEAT)) {
        if (st->flags & VFX_MIRROR_S) w1s = WRAP_MIRROR;
        if (st->flags & VFX_MIRROR_T) w1t = WRAP_MIRROR;
    }
    if (tev) w1s = (st->tev_wrap2 & 3) % 3, w1t = ((st->tev_wrap2 >> 2) & 3) % 3;   // (WRAP_* are tev_wrap2's codes)
    if (!tev && st->prog == VFX_PROG_EFT && (st->wrap23[0] & 16)) w1s = (st->wrap23[0] & 3) % 3, w1t = ((st->wrap23[0] >> 2) & 3) % 3;   // (the sampler's own wrap: VfxState.wrap23)
    const GfxStageInfo *fi = &p->info[GFX_STAGE_FRAGMENT];
    SDL_GPUTextureSamplerBinding sb[GFX_SHADER_MAX_SAMPLERS];
    u32 nsb = fi->num_samplers < GFX_SHADER_MAX_SAMPLERS ? fi->num_samplers : GFX_SHADER_MAX_SAMPLERS;
    for (u32 k = 0; k < nsb; k++) sb[k].texture = s_v.black, sb[k].sampler = s_v.smp[1][0][0];
    const bool soft = st->soft > 0.0F && s_v.soft_ok && lin < 2;
    struct { const char *name; SDL_GPUTexture *tex; SDL_GPUSampler *smp; } want[5] = {
        { "u_tex", t0, smp_for(nearest, w0s, w0t) },
        { "u_tex2", t1, smp_for(false, w1s, w1t) },
        { "u_tex3", t2, eft && (st->eft & EFT_T2_RED) ? smp_for(false, WRAP_CLAMP, WRAP_CLAMP)   // (an effect's colour ramp is clamped)
                         : eft && (st->wrap23[1] & 16) ? smp_for(false, (st->wrap23[1] & 3) % 3, ((st->wrap23[1] >> 2) & 3) % 3) : smp_for(false, w1s, w1t) },
        { "u_fbtex", s_v.fb ? s_v.fb : s_v.black, smp_for(false, WRAP_CLAMP, WRAP_CLAMP) },
        { "u_depth", soft ? s_v.dcopy : s_v.black, smp_for(true, WRAP_CLAMP, WRAP_CLAMP) },
    };
    for (int k = 0; k < 5; k++) {
        int slot = gfx_program_sampler(p, GFX_STAGE_FRAGMENT, want[k].name);
        if (slot >= 0 && (u32)slot < nsb) sb[slot].texture = want[k].tex, sb[slot].sampler = want[k].smp;
    }
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    // inside a pushed mesh target the meshes draw upside down (mesh_gpu.c G.flip: the target is read back or sampled the
    // GL way up); the effects drawn with them flip alike (clip y negated; their triangles are not culled)
    f32 vpf[16];
    if (mesh_gpu_flipped()) {
        memcpy(vpf, vp, sizeof vpf);
        for (int c = 0; c < 4; c++) vpf[c * 4 + 1] = -vpf[c * 4 + 1];
        vp = vpf;
    }
    gpu2d_set(&u, p, GFX_STAGE_VERTEX, "u_vp", vp, 64);
    s32 has_tex = st->tex ? 1 : 0;
    s32 cmp[4] = { st->cmp0, st->cmp1, st->op, 0 };
    f32 ref[4] = { (f32)st->ref0 / 255.0F, (f32)st->ref1 / 255.0F, 0.0F, 0.0F };
    f32 rect[4] = { 0.0F, 0.0F, (f32)tw, (f32)th };
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_has_tex", &has_tex, 4);
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_cmp", cmp, 16);
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_ref", ref, 16);
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_fbk", &st->fb_k, 4);
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_fbm", st->fb_m, 16);
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_rect", rect, 16);
    s32 em = st->eft | st->eft2 << 8 | (st->mixlin ? 1 << 16 : 0);   // (EFT_* bits, EFT2_* from bit 8, VfxState.mixlin bit 16)
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_eftm", &em, 4);
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_eftk", st->eft_k, 16);   // (a plain op reads the colour gain)
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_lin", &lin, 4);
    f32 sk[4] = { soft ? 1.0F / st->soft : 0.0F, 0.0F, s_v.soft_z[0], s_v.soft_z[1] };
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_soft", sk, 16);
    f32 bx0[4] = { st->box_c[0], st->box_c[1], st->box_c[2], st->box_w > 0.0F ? 1.0F / st->box_w : 0.0F }, bx1[4] = { st->box_h[0], st->box_h[1], st->box_h[2], 0.0F };
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_box0", bx0, 16);   // (VfxState.box_w)
    gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_box1", bx1, 16);
    if (tev) {
        s32 t01[4] = { (s32)st->tev[0][0], (s32)st->tev[0][1], (s32)st->tev[1][0], (s32)st->tev[1][1] };
        s32 t23[4] = { (s32)st->tev[2][0], (s32)st->tev[2][1], (s32)st->tev[3][0], (s32)st->tev[3][1] };
        s32 ts[4] = { (s32)st->tev_src, st->tev_n, st->tex2 ? 1 : 0, 0 };
        gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_tev01", t01, 16);
        gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_tev23", t23, 16);
        gpu2d_set(&u, p, GFX_STAGE_FRAGMENT, "u_tevs", ts, 16);
    }
    mesh_gpu_apply_vs(rp);   // (a pass split by the vertex write or a frame-buffer copy has the default cut: put the models' back)
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, vb, 1);
    if (nsb) SDL_BindGPUFragmentSamplers(rp, 0, sb, nsb);
    gpu2d_push(gfx_gpu_cmdbuf(dev), p, &u);
    SDL_DrawGPUPrimitives(rp, count, 1, first, 0);
    if (drawlog_armed()) {   // (tools/gfxref/fddiff.py: the textures by handle, the op's flags and blend mode)
        char tx[48], lbl[32];
        SDL_snprintf(tx, sizeof tx, "h%u,h%u,h%u", (unsigned)st->tex, (unsigned)st->tex2, (unsigned)st->tex3);
        SDL_snprintf(lbl, sizeof lbl, "f%x.b%u", (unsigned)st->flags, (unsigned)st->blend);
        drawlog_draw("vfx", count, &gs, tx, lbl);
    }
    return true;
}

// The scene rewritten in linear light (mode 2) or back in its display encoding (3) through a copy of itself: around a run of VfxState.lin ops on a
// float target, so their blend factors act on linear values (Smash Ultimate's effects blend in the game's linear scene target; claim
// ult.vfx.blend-linear). `qb`: a clip-space quad in the stream.
static bool lin_convert(GfxDevice *dev, GfxTarget *tgt, u32 tw, u32 th, const SDL_GPUBufferBinding *qb, s32 mode)
{
    static const f32 ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!tgt || !tw || !th || !fb_copy(dev, tgt, tw, th)) return false;
    VfxState st = vfx_state_default();
    st.flags = VFX_FB;
    return draw_op(dev, &st, qb, 0, 6, ident, tw, th, mode);
}

// $SM_DRAWLOG: an `E` line per tagged run of triangles under one state (drawlog.h): what an adapter's emitter put into the world this frame.
static void log_tags(const VfxDrawList *dl)
{
    for (u32 ti = 0; ti < dl->ntag; ti++) {
        const VfxTag *tg = &dl->tag[ti];
        const u32 v1 = ti + 1 < dl->ntag ? dl->tag[ti + 1].nv : dl->nv;
        for (u32 i = 0; i < dl->nop; i++) {
            const VfxOp *o = &dl->op[i];
            if (o->kind != VFX_OP_TRIS) continue;
            const u32 a = o->first > tg->nv ? o->first : tg->nv, b = o->first + o->count < v1 ? o->first + o->count : v1;
            if (a >= b) continue;
            f32 lo[3] = { 1e30F, 1e30F, 1e30F }, hi[3] = { -1e30F, -1e30F, -1e30F };
            f64 c[3] = { 0, 0, 0 }, pc[4] = { 0, 0, 0, 0 }, ec[4] = { 0, 0, 0, 0 };
            for (u32 k = a; k < b; k++) {
                const VfxVert *vv = &dl->v[k];
                for (int j = 0; j < 3; j++) {
                    if (vv->pos[j] < lo[j]) lo[j] = vv->pos[j];
                    if (vv->pos[j] > hi[j]) hi[j] = vv->pos[j];
                    c[j] += (f64)vv->pos[j];
                }
                for (int j = 0; j < 4; j++) pc[j] += (f64)vv->prim[j], ec[j] += (f64)vv->env[j];
            }
            const f64 n = (f64)(b - a);
            char ln[1536];
            int w = SDL_snprintf(ln, sizeof ln, "E t=%llu %s n=%u bl=%u fl=%x pg=%u eft=%x ek=%.4g,%.4g,%.4g,%.4g cmp=%u.%u tx=h%u,h%u,h%u bb=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f c=%.3f,%.3f,%.3f"
                                 " pc=%.3f,%.3f,%.3f,%.3f ec=%.3f,%.3f,%.3f,%.3f q=",
                                 (unsigned long long)drawlog_tick(), tg->text, (unsigned)(b - a), (unsigned)o->st.blend, (unsigned)o->st.flags, (unsigned)o->st.prog, (unsigned)o->st.eft,
                                 (double)o->st.eft_k[0], (double)o->st.eft_k[1], (double)o->st.eft_k[2], (double)o->st.eft_k[3], (unsigned)o->st.cmp0, (unsigned)o->st.ref0,
                                 (unsigned)o->st.tex, (unsigned)o->st.tex2, (unsigned)o->st.tex3, (double)lo[0], (double)lo[1], (double)lo[2], (double)hi[0], (double)hi[1], (double)hi[2],
                                 c[0] / n, c[1] / n, c[2] / n, pc[0] / n / 255.0, pc[1] / n / 255.0, pc[2] / n / 255.0, pc[3] / n / 255.0, ec[0] / n / 255.0, ec[1] / n / 255.0,
                                 ec[2] / n / 255.0, ec[3] / n / 255.0);
            // the first quads (six vertices each, vfx_dl_quad's order: corners 0 1 2 0 2 3): centre and half-diagonal
            for (u32 k = a, nq = 0; k + 6 <= b && nq < 8 && w > 0 && w < (int)sizeof ln - 64; k += 6, nq++) {
                const VfxVert *q = &dl->v[k];
                const f32 cx = (q[0].pos[0] + q[2].pos[0]) * 0.5F, cy = (q[0].pos[1] + q[2].pos[1]) * 0.5F, cz = (q[0].pos[2] + q[2].pos[2]) * 0.5F;
                const f32 dx = q[0].pos[0] - cx, dy = q[0].pos[1] - cy, dz = q[0].pos[2] - cz;
                w += SDL_snprintf(ln + w, sizeof ln - (size_t)w, "%s%.3f,%.3f,%.3f,%.3f", nq ? ";" : "", (double)cx, (double)cy, (double)cz, (double)SDL_sqrtf(dx * dx + dy * dy + dz * dz));
            }
            drawlog_line(ln);
        }
    }
}

static void list_draw(const VfxDrawList *dl, const VfxView *v, const MeshView *const *fighter_lights)
{
    if (!s_v.ok || !dl || !dl->nop) return;
    if (drawlog_armed() && dl->ntag) log_tags(dl);
    GfxDevice *dev = s_v.dev;
    if (!gfx_gpu_pass(dev)) {
        if (!s_v.warned_nopass) SDL_Log("vfx: no render pass is open; the effects are not drawn");
        s_v.warned_nopass = true;
        return;
    }
    GfxTarget *tgt = NULL;
    gfx_gpu_pass_active_target(dev, &tgt);
    u32 tw = 0, th = 0;
    if (tgt) gfx_target_size(tgt, &tw, &th);
    pump_pending();   // (rides the split the vertex write makes)
    // one upload for the frame's triangles (this splits the pass: its handle is fetched again after)
    SDL_GPUBufferBinding vb = { 0 };
    bool have_vb = false;
    if (dl->nv) {
        have_vb = gfx_gpu_stream_write(dev, dl->v, dl->nv * (u32)sizeof(VfxVert), &vb);
        if (!have_vb) s_v.st.skip_stream++;
    }
    // linear-light runs (VfxState.lin): only on a float target (an 8-bit one has no room for decoded darks), with a quad for the conversions
    SDL_GPUBufferBinding qb = { 0 };
    bool have_q = false, lin_now = false;
    {
        SDL_GPUTextureFormat cf0, df0;
        bool any = false;
        for (u32 i = 0; i < dl->nop && !any; i++) any = dl->op[i].kind == VFX_OP_TRIS && dl->op[i].st.lin && dl->op[i].count;
        if (any && have_vb && tgt && gfx_gpu_pass_formats(dev, &cf0, &df0) && cf0 == SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT && !SDL_getenv("SM_FX_NOLIN")) {
            VfxVert q[6];
            static const f32 kC[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
            memset(q, 0, sizeof q);
            for (int k = 0; k < 6; k++) q[k].pos[0] = kC[k][0], q[k].pos[1] = kC[k][1], memset(q[k].prim, 255, 4);
            have_q = gfx_gpu_stream_write(dev, q, (u32)sizeof q, &qb);
        }
    }
    bool fb_done = false, fb_ok = false, depth_done = false;
    static int soft_off = -1;   // ($SM_VFX_NOSOFT=1: soft particles drawn hard, as before)
    if (soft_off < 0) soft_off = SDL_getenv("SM_VFX_NOSOFT") != NULL;
    s_v.soft_ok = false;
    s_v.soft_z[0] = v->proj[5], s_v.soft_z[1] = v->proj[6];
    for (u32 i = 0; i < dl->nop; i++) {
        const VfxOp *o = &dl->op[i];
        if (o->kind == VFX_OP_TRIS && (!have_vb || !o->count)) continue;
        const bool want_lin = have_q && o->kind == VFX_OP_TRIS && o->st.lin;
        if (want_lin != lin_now) {   // (a failed decode leaves the scene encoded and the run blends encoded)
            if (lin_convert(dev, tgt, tw, th, &qb, want_lin ? 2 : 3)) lin_now = want_lin, s_v.st.lin_converts++;
            else if (want_lin) have_q = false;   // (not tried again this frame)
            fb_done = false;
        }
        if (o->kind == VFX_OP_MODEL) {
            if (!s_v.has_models || !s_v.models.draw) {
                s_v.st.skip_model++;
                if (!s_v.warned_model) SDL_Log("vfx: model effects are not drawn (no mesh renderer on the gpu backend)");
                s_v.warned_model = true;
                continue;
            }
            MeshView m;
            model_view(&m, fighter_lights, o, v);
            memcpy(m.tint, o->tint, sizeof m.tint);
            if (v->model_zbias != 0.0F && !(o->mflags & VFX_MODEL_NO_ZBIAS)) {
                // view_proj x a world translation along the eye's +z axis (toward the viewer)
                f32 zb = v->model_zbias * (o->units > 0.0F ? o->units : 1.0F);
                f32 t[3] = { v->inv_view[0][2] * zb, v->inv_view[1][2] * zb, v->inv_view[2][2] * zb };
                for (int r = 0; r < 4; r++)
                    m.view_proj[12 + r] = v->view_proj[12 + r] + v->view_proj[r] * t[0] + v->view_proj[4 + r] * t[1] + v->view_proj[8 + r] * t[2];
            }
            s_v.models.draw(s_v.models.user, o->model, &dl->parts[o->first], o->count, &dl->pal[o->pal_first], o->npal, &m);
            continue;
        }
        const VfxState *st = &o->st;
        if (st->prog != VFX_PROG_EFT && (st->flags & VFX_FB)) {
            if (!fb_done) {   // at most one copy a draw: every FB op reads the scene as it was when the first was reached
                fb_done = true;
                fb_ok = tgt && tw && th && fb_copy(dev, tgt, tw, th);
            }
            if (!fb_ok) {
                s_v.st.skip_fb++;
                if (!s_v.warned_fb) SDL_Log("vfx: refraction effects are not drawn (the target can't be copied: draw the match into an RGBA8 canvas)");
                s_v.warned_fb = true;
                continue;
            }
        }
        if (st->soft > 0.0F && !depth_done && v->proj[0] == 0.0F && !soft_off) {   // a soft particle: one copy of the depth a draw, at the first
            depth_done = true;
            s_v.soft_ok = depth_copy(dev, tgt, tw, th);
        }
        if (!draw_op(dev, st, &vb, o->first, o->count, v->view_proj, tw, th, lin_now ? 1 : 0)) return;
    }
    if (lin_now) lin_convert(dev, tgt, tw, th, &qb, 3), s_v.st.lin_converts++;
}

void vfx_gpu_draw(const VfxDrawList *dl, const VfxView *v, const MeshView *const *fighter_lights)
{
    list_draw(dl, v, fighter_lights);
}
#endif
