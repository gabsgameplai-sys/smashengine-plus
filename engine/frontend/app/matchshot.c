// matchshot.c — see matchshot.h.
#include "matchshot.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx.h"
#ifdef SM_GPU
#include "css/cssgpu.h"
#endif

typedef struct Shot {
    bool on;
    u32 tick;          // the World tick it shows (a hit's IMPACT, or the decision)
    u32 w, h;
    u64 age;           // when it was taken (the eviction's clock)
    GfxTarget *t;
} Shot;

static struct {
    bool tried, ready;
    Shot s[MS_MAX];
    u64 clock;
    s32 last_phase;
    u32 want[64];      // this frame's wanted ticks (matchshot_want -> matchshot_end)
    s32 nwant;
    bool plan_on;      // matchshot_plan
    u32 plan_key[64], plan_at[64];
    s32 nplan;
#ifdef SM_GPU
    CgProg copy, quad;
    GfxTarget *frz;    // matchshot_freeze: the paused match's frame, the window's size
    u32 frz_w, frz_h;
    bool frz_ok;
#endif
} M = { .last_phase = -1 };

// The ticks the log references now: every hit's IMPACT (its candidates, last landed hits, kept kills) and the decision.
static s32 referenced(const KillLog *l, u32 *out, s32 max)
{
    s32 n = 0;
#define ADD(t)                                                                       \
    do {                                                                             \
        const u32 t_ = (t);                                                          \
        bool dup_ = false;                                                           \
        for (s32 k_ = 0; k_ < n; k_++) dup_ |= out[k_] == t_;                        \
        if (!dup_ && n < max) out[n++] = t_;                                         \
    } while (0)
    for (s32 v = 0; v < KF_PORTS; v++)
        for (s32 a = 0; a < KF_PORTS; a++)
            if (l->cand[v][a]) ADD(kf_moment_tick(l->cand[v][a], KF_MOMENT_IMPACT));
    for (s32 a = 0; a < KF_PORTS; a++) {
        if (l->land_tick[a]) ADD(kf_moment_tick(l->land_tick[a], KF_MOMENT_IMPACT));
        const s32 nk = l->nkill[a] < KF_PER_PLAYER ? l->nkill[a] : KF_PER_PLAYER;
        for (s32 i = 0; i < nk; i++)
            if (l->kill[a][i].tick) ADD(kf_moment_tick(l->kill[a][i].tick, KF_MOMENT_IMPACT));
    }
    if (l->decided_tick) ADD(l->decided_tick);
#undef ADD
    return n;
}

static Shot *find(u32 tick)
{
    for (s32 i = 0; i < MS_MAX; i++)
        if (M.s[i].on && M.s[i].tick == tick) return &M.s[i];
    return NULL;
}

void matchshot_clear(void)
{
    for (s32 i = 0; i < MS_MAX; i++) M.s[i].on = false;   // (the textures are kept for reuse)
}

void matchshot_plan(bool on, const u32 *key, const u32 *at, s32 n)
{
    M.plan_on = on, M.nplan = 0;
    for (s32 i = 0; on && i < n && i < 64; i++) M.plan_key[M.nplan] = key[i], M.plan_at[M.nplan++] = at[i];
}

// How far apart two bodies stand, in their mean height: the gap between the boxes (negative: they overlap, by the overlap's lesser side).
static f32 gap_of(const MsBox *a, const MsBox *b)
{
    const f32 gx = a->l > b->r ? a->l - b->r : b->l > a->r ? b->l - a->r : -(a->r < b->r ? a->r - b->l : b->r - a->l);
    const f32 gy = a->b > b->t ? a->b - b->t : b->b > a->t ? b->b - a->t : -(a->t < b->t ? a->t - b->b : b->t - a->b);
    const f32 g = gx > gy ? gx : gy, h = 0.5F * ((a->t - a->b) + (b->t - b->b));
    return h > 1e-3F ? g / h : 0.0F;
}

// One search of the window: the first frame passing (the victim launched unless `any_kb`, within `gap_max`, at least `front_min` in front).
static bool pick_pass(u32 impact, s32 a, s32 v, u32 w0, u32 n, const MsBox (*boxes)[KF_PORTS], f32 gap_max, f32 front_min, bool any_kb, s32 *why, u32 *at)
{
    for (u32 t = impact + 1u; t <= impact + MS_AFTER; t++) {
        if (t < w0 || t - w0 >= n) continue;
        const MsBox *ba = &boxes[t - w0][a], *bv = &boxes[t - w0][v];
        if (!ba->ok || !bv->ok) {
            if (why) why[3]++;
            continue;
        }
        const f32 h = 0.5F * ((ba->t - ba->b) + (bv->t - bv->b));
        const f32 front = ba->facing >= 0.0F ? bv->l - ba->r : ba->l - bv->r;   // (edge to edge along the facing; negative: behind or overlapping)
        if (!bv->kb && !any_kb) {
            if (why) why[0]++;
            continue;
        }
        if (gap_of(ba, bv) > gap_max) {
            if (why) why[1]++;
            continue;
        }
        if (h <= 1e-3F || front / h < front_min) {
            if (why) why[2]++;
            continue;
        }
        *at = t;
        return true;
    }
    return false;
}

bool matchshot_pick(u32 impact, s32 a, s32 v, bool ko, u32 w0, u32 n, const MsBox (*boxes)[KF_PORTS], u32 *at)
{
    if (a < 0 || a >= KF_PORTS || v < 0 || v >= KF_PORTS || a == v || !boxes) return false;
    s32 why[4] = { 0, 0, 0, 0 };   // (the log: frames refused for want of knockback, too far apart, not in front, no boxes)
    if (pick_pass(impact, a, v, w0, n, boxes, MS_GAP_MAX, MS_FRONT_MIN, false, why, at)) {
        return true;
    }
    if (ko) {   // a KO always has a picture: farther apart, then any distance in front, then the first launched frame, then the impact's
        bool ok = pick_pass(impact, a, v, w0, n, boxes, MS_GAP_MAX_KO, MS_FRONT_MIN, false, NULL, at);
        if (!ok) ok = pick_pass(impact, a, v, w0, n, boxes, 1e9F, MS_FRONT_MIN, false, NULL, at);
        if (!ok) ok = pick_pass(impact, a, v, w0, n, boxes, 1e9F, -1e9F, false, NULL, at);
        if (!ok) *at = impact;
        return true;
    }
    return false;
}

bool matchshot_want(const FSession *s)
{
    M.nwant = 0;
    if (!s) return false;
    const s32 ph = (s32)s->st.phase;
    if (ph == SESSION_LOADING && M.last_phase != SESSION_LOADING) matchshot_clear(), M.plan_on = false;   // (a new match: the last one's shots go)
    M.last_phase = ph;
    if (ph != SESSION_MATCH || gfx_backend_is_gl()) return false;
    const u32 now = s->sim.world.tick;
    if (M.plan_on) {   // the plan's frames, each kept under its hit's key
        for (s32 i = 0; i < M.nplan; i++)
            if (now >= M.plan_at[i] && now <= M.plan_at[i] + 2u && !find(M.plan_key[i]) && M.nwant < 64) M.want[M.nwant++] = M.plan_key[i];
        return M.nwant > 0;
    }
    u32 refs[64];
    const s32 n = referenced(&s->st.kills, refs, 64);
    for (s32 i = 0; i < n; i++)   // (a frame up to two ticks late still shows the moment: a slow frame steps several ticks)
        if (now >= refs[i] && now <= refs[i] + 2u && !find(refs[i]) && M.nwant < 64) M.want[M.nwant++] = refs[i];
    return M.nwant > 0;
}

#ifdef SM_GPU
// The capture onto the screen, whole and opaque (it is natural, row 0 the top: v flipped as the canvas blit's).
static const char *const kCopyGLSL =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() { o = vec4(texture(u_src, vec2(v_uv.x, 1.0 - v_uv.y)).rgb, 1.0); }\n"
    "#endif\n";
// A kept shot as the paper's picture: the quad u_a.xy u_a.zw u_b.xy u_b.zw (clip: top left, top right, bottom right, bottom left of the
// picture), at opacity u_k.x. Premultiplied.
static const char *const kQuadGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_a;\n"
    "uniform vec4 u_b;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  int i = gl_VertexID == 0 || gl_VertexID == 3 ? 0 : gl_VertexID == 1 ? 1 : gl_VertexID == 2 || gl_VertexID == 4 ? 2 : 3;\n"
    "  vec2 p = i == 0 ? u_a.xy : i == 1 ? u_a.zw : i == 2 ? u_b.xy : u_b.zw;\n"
    "  v_uv = vec2(i == 1 || i == 2 ? 1.0 : 0.0, i >= 2 ? 1.0 : 0.0);\n"
    "  gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec4 u_k;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() { o = vec4(texture(u_src, v_uv).rgb * u_k.x, u_k.x); }\n"
    "#endif\n";

static bool init(void)
{
    if (M.ready) return true;
    if (M.tried) return false;
    M.tried = true;
    GfxDevice *dev = cg_dev();
    if (!dev || !cg_init()) return false;
    if (!cg_compile(&M.copy, kCopyGLSL, false, NULL, "match shot copy") || !cg_compile(&M.quad, kQuadGLSL, false, NULL, "match shot")) {
        SDL_Log("matchshot: the shaders didn't build; the victory screen keeps its placeholder");
        return false;
    }
    const SDL_GPUTextureFormat scr = gfx_gpu_screen_format(dev), none = SDL_GPU_TEXTUREFORMAT_INVALID;
    cg_warm(&M.copy, CG_OPAQUE, scr, none);
    cg_warm(&M.quad, CG_PREMUL, scr, none);
    M.ready = true;
    return true;
}

static void reopen_screen(GfxDevice *dev, bool clear_depth)
{
    GfxPassDesc pd = { 0 };
    pd.depth_load = clear_depth ? GFX_LOAD_CLEAR : GFX_LOAD_LOAD;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    gfx_pass_begin(dev, &pd);
}

// A slot for a new shot: a free one, else the oldest the log no longer references, else the oldest.
static Shot *slot(const KillLog *l)
{
    u32 refs[64];
    const s32 n = referenced(l, refs, 64);
    Shot *best = NULL;
    for (s32 i = 0; i < MS_MAX; i++) {
        Shot *s = &M.s[i];
        if (!s->on) return s;
        bool ref = false;
        for (s32 k = 0; k < n; k++) ref |= refs[k] == s->tick;
        if (!ref && (!best || s->age < best->age)) best = s;
    }
    if (best) return best;
    best = &M.s[0];
    for (s32 i = 1; i < MS_MAX; i++)
        if (M.s[i].age < best->age) best = &M.s[i];
    return best;
}
#endif

bool matchshot_begin(void)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (!dev || !init()) return false;
    gfx_pass_end(dev);
    if (!gfx_gpu_screen_capture_begin(dev)) {
        reopen_screen(dev, false);
        M.nwant = 0;
        return false;
    }
    reopen_screen(dev, true);
    return true;
#else
    return false;
#endif
}

void matchshot_end(const FSession *s, const s32 *rect, u32 w, u32 h)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (!dev) return;
    gfx_pass_end(dev);
    gfx_gpu_screen_capture_end(dev);
    u32 cw = 0, ch = 0;
    SDL_GPUTexture *cap = gfx_gpu_screen_capture(dev, &cw, &ch);
    // the match's area of the capture (top-left origin), scaled to MS_W wide
    u32 rx = 0, ry = 0, rw = cw, rh = ch;
    if (rect && rect[2] > 0 && rect[3] > 0 && cw && ch) {
        rw = (u32)rect[2] < cw ? (u32)rect[2] : cw, rh = (u32)rect[3] < ch ? (u32)rect[3] : ch;
        rx = (u32)(rect[0] > 0 ? rect[0] : 0);
        const s32 top = (s32)ch - rect[1] - (s32)rh;
        ry = (u32)(top > 0 ? top : 0);
    }
    if (rw && rh) {   // the picture's shape (the paper's 4:3): the area's middle, cut on its long side
        if ((f32)rw > (f32)rh * MS_ASPECT) {
            const u32 nw = (u32)((f32)rh * MS_ASPECT + 0.5F);
            rx += (rw - nw) / 2u, rw = nw;
        } else {
            const u32 nh = (u32)((f32)rw / MS_ASPECT + 0.5F);
            ry += (rh - nh) / 2u, rh = nh;
        }
    }
    if (cap && rw && rh && s) {
        const u32 dw = MS_W, dh = (u32)((f32)MS_W / MS_ASPECT + 0.5F);
        for (s32 i = 0; i < M.nwant; i++) {
            Shot *sh = slot(&s->st.kills);
            if (sh->t && (sh->w != dw || sh->h != dh)) gfx_target_destroy(dev, sh->t), sh->t = NULL;
            if (!sh->t) sh->t = gfx_target_create(dev, dw, dh, GFX_FMT_RGBA8, false), sh->w = dw, sh->h = dh;
            if (!sh->t) break;
            SDL_GPUBlitInfo bi;
            memset(&bi, 0, sizeof bi);
            bi.source.texture = cap, bi.source.x = rx, bi.source.y = ry, bi.source.w = rw, bi.source.h = rh;
            bi.destination.texture = gfx_gpu_target_texture(sh->t), bi.destination.w = dw, bi.destination.h = dh;
            bi.load_op = SDL_GPU_LOADOP_DONT_CARE, bi.filter = SDL_GPU_FILTER_LINEAR;
            SDL_BlitGPUTexture(gfx_gpu_cmdbuf(dev), &bi);
            sh->on = true, sh->tick = M.want[i], sh->age = ++M.clock;
        }
    }
    M.nwant = 0;
    reopen_screen(dev, false);
    SDL_GPUTextureFormat cf, df;
    if (cap && gfx_gpu_pass_formats(dev, &cf, &df)) {   // the frame itself, onto the screen
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        CgTex t = { "u_src", cap, false, false };
        cg_draw(&M.copy, cg_pipeline(&M.copy, CG_OPAQUE, cf, df, false), &u, &t, 1, NULL, 3);
    }
    (void)w, (void)h;
#else
    (void)s, (void)rect, (void)w, (void)h;
#endif
}

// ---- the paused match under the select screen appearing (matchshot.h matchshot_freeze_*) ----

bool matchshot_freeze_ready(u32 w, u32 h)
{
#ifdef SM_GPU
    return M.frz_ok && M.frz && M.frz_w == w && M.frz_h == h;
#else
    (void)w, (void)h;
    return false;
#endif
}

bool matchshot_freeze_begin(void)
{
#ifdef SM_GPU
    M.frz_ok = false;
    GfxDevice *dev = cg_dev();
    if (gfx_backend_is_gl() || !dev || !init()) return false;
    gfx_pass_end(dev);
    if (!gfx_gpu_screen_capture_begin(dev)) {
        reopen_screen(dev, false);
        return false;
    }
    reopen_screen(dev, true);
    return true;
#else
    return false;
#endif
}

#ifdef SM_GPU
static void freeze_blit(GfxDevice *dev)   // (the kept frame onto the screen's open pass, whole and opaque)
{
    SDL_GPUTextureFormat cf, df;
    if (!M.frz || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    CgTex t = { "u_src", gfx_gpu_target_texture(M.frz), false, false };
    cg_draw(&M.copy, cg_pipeline(&M.copy, CG_OPAQUE, cf, df, false), &u, &t, 1, NULL, 3);
}
#endif

void matchshot_freeze_end(u32 w, u32 h)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (!dev) return;
    gfx_pass_end(dev);
    gfx_gpu_screen_capture_end(dev);
    u32 cw = 0, ch = 0;
    SDL_GPUTexture *cap = gfx_gpu_screen_capture(dev, &cw, &ch);
    if (cap && cw && ch) {
        if (M.frz && (M.frz_w != cw || M.frz_h != ch)) gfx_target_destroy(dev, M.frz), M.frz = NULL;
        if (!M.frz) M.frz = gfx_target_create(dev, cw, ch, GFX_FMT_RGBA8, false), M.frz_w = cw, M.frz_h = ch;
        if (M.frz) {
            SDL_GPUBlitInfo bi;
            memset(&bi, 0, sizeof bi);
            bi.source.texture = cap, bi.source.w = cw, bi.source.h = ch;
            bi.destination.texture = gfx_gpu_target_texture(M.frz), bi.destination.w = cw, bi.destination.h = ch;
            bi.load_op = SDL_GPU_LOADOP_DONT_CARE, bi.filter = SDL_GPU_FILTER_NEAREST;
            SDL_BlitGPUTexture(gfx_gpu_cmdbuf(dev), &bi);
            M.frz_ok = cw == w && ch == h;
        }
    }
    reopen_screen(dev, false);
    if (M.frz_ok) freeze_blit(dev);
    else if (cap) {   // (no copy kept: this frame's capture onto the screen, the next frame draws the match again)
        SDL_GPUTextureFormat cf, df;
        if (gfx_gpu_pass_formats(dev, &cf, &df)) {
            Gpu2DBlocks u;
            gpu2d_blocks_init(&u);
            CgTex t = { "u_src", cap, false, false };
            cg_draw(&M.copy, cg_pipeline(&M.copy, CG_OPAQUE, cf, df, false), &u, &t, 1, NULL, 3);
        }
    }
#else
    (void)w, (void)h;
#endif
}

void matchshot_freeze_draw(void)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (dev && M.frz_ok) freeze_blit(dev);
#endif
}

void matchshot_freeze_drop(void)
{
#ifdef SM_GPU
    if (!M.frz) return;
    GfxDevice *dev = cg_dev();
    if (dev) gfx_target_destroy(dev, M.frz);
    M.frz = NULL, M.frz_ok = false, M.frz_w = M.frz_h = 0;
#endif
}

void matchshot_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (gfx_backend_is_gl() || !M.ready) return;
    const Shot *sh = find(c->arg[0]);
    if (!sh || !sh->t) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    // the picture's corners: about its centre (c->x, c->y), c->w x c->h, turned (rgba's low 16 bits: tenths of a degree, clockwise on screen)
    const f32 deg = (f32)(s16)(c->rgba & 0xFFFFu) * 0.1F, r = deg * 0.017453292519943295F, cs = cosf(r), sn = sinf(r);
    const f32 alpha = (f32)(c->rgba >> 24) / 255.0F, hw = c->w * 0.5F, hh = c->h * 0.5F;
    const f32 lx[4] = { -hw, hw, hw, -hw }, ly[4] = { -hh, -hh, hh, hh };
    f32 q[8];
    for (s32 i = 0; i < 4; i++) {
        const f32 x = c->x + lx[i] * cs - ly[i] * sn, y = c->y + lx[i] * sn + ly[i] * cs;
        q[i * 2] = x * xform[0] + xform[2], q[i * 2 + 1] = y * xform[1] + xform[3];
    }
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 k[4] = { alpha, 0, 0, 0 };
    cg_set(&u, &M.quad, "u_a", q, 16), cg_set(&u, &M.quad, "u_b", q + 4, 16), cg_set(&u, &M.quad, "u_k", k, 16);
    CgTex t = { "u_src", gfx_gpu_target_texture(sh->t), true, false };
    cg_draw(&M.quad, cg_pipeline(&M.quad, CG_PREMUL, cf, df, false), &u, &t, 1, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void matchshot_shutdown(void)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    for (s32 i = 0; i < MS_MAX; i++)
        if (M.s[i].t && dev) gfx_target_destroy(dev, M.s[i].t), M.s[i].t = NULL;
    if (M.ready) cg_destroy(&M.copy), cg_destroy(&M.quad);
#endif
    memset(&M, 0, sizeof M);
    M.last_phase = -1;
}
