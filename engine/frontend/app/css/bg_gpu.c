// bg_gpu.c — the Metalheart background on SDL_GPU (bg.c is the gl half and the shared state; docs/sdl_gpu_port.md "Phase 2b").
// The same GLSL bodies (bg_glsl). Each pass into a target that is sampled afterwards is compiled with SM_RT_FLIP (its memory is GL's),
// the grade into the canvas is natural-orientation (its gl_FragCoord is mapped back in the body, FRAGXY) and so is the brightness
// map's grade (a flipped pass again, read back as GL reads: rows bottom first). Pipelines are built at init: see bgg_init.
#ifdef SM_GPU
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bg_gpu.h"
#include "cssgpu.h"

#define NBLOOM 5
#define FL_BAND_BYTES (4u << 20)   // a frame's share of the flame upload (the ring is 16 MB: portraits and the atlas use it too)

typedef struct Rt { GfxTarget *t; u32 w, h; } Rt;

static struct {
    bool ready;
    CgProg layers, scene, comb, down, up, grade, grade_lum;
    Rt layers_t, scene_t, comb_t, bloom[NBLOOM], lum_t;
    // geometry: the static scene's vertex buffer, and a new one being uploaded in bands
    SDL_GPUBuffer *sbuf, *pbuf;
    s32 sn, pn;
    BgVert *pv;
    u32 pdone;
    bool pending;            // a new static buffer is being uploaded
    BgParams geo_key, pend_key;
    bool have_geo;
    BgVert *rib;
    s32 rib_cap;
    // flames: textures [flame][slot], the slots' roles
    SDL_GPUTexture *ft[3][3];
    s32 fsize[3];            // each slot's size (all three flames share it)
    s32 prev, next;          // slot indices (-1: none yet); equal after a first render
    s32 stage;               // the slot a job is filling (-1: none)
    s32 job_flame, job_row, job_size;
    bool job_first;
    u16 *half;               // the job's three renders as halves
    size_t half_cap;
    SDL_GPUTexture *dummy;
    GfxReadback *rb;
    bool lum_pending;
    f32 lum_px[BG_LUM_W * BG_LUM_H];
    u32 w, h, sw, sh;
    f32 layer_scale;
    bool flame_only, scene_clear, have_bloom;
    u32 frame;
} G;

static GfxDevice *dev(void) { return cg_dev(); }

// ---- f32 -> f16 (round to nearest; overflow clamps to the largest finite half) ----
static u16 f2h(f32 f)
{
    union { f32 f; u32 u; } v = { f };
    const u32 x = v.u, sign = (x >> 16) & 0x8000u, m = x & 0x7fffffu;
    s32 e = (s32)((x >> 23) & 0xffu) - 127 + 15;
    if (((x >> 23) & 0xffu) == 0xffu) return (u16)(sign | (m ? 0x7e00u : 0x7bffu));
    if (e >= 31) return (u16)(sign | 0x7bffu);
    if (e <= 0) {
        if (e < -10) return (u16)sign;
        const u32 mm = m | 0x800000u, sh = (u32)(14 - e);
        u32 r = mm >> sh;
        if ((mm >> (sh - 1)) & 1u) r++;
        return (u16)(sign | r);
    }
    u32 r = sign | ((u32)e << 10) | (m >> 13);
    if (m & 0x1000u) r++;
    return (u16)r;
}
static f32 h2f(u16 h)
{
    const u32 sign = (u32)(h & 0x8000u) << 16, e = (h >> 10) & 0x1fu, m = h & 0x3ffu;
    union { f32 f; u32 u; } v;
    if (!e) {
        if (!m) { v.u = sign; return v.f; }
        f32 f = (f32)m * (1.0F / 16777216.0F);   // 2^-24
        return sign ? -f : f;
    }
    v.u = sign | (e == 31 ? 0x7f800000u | (m << 13) : ((e + 112) << 23) | (m << 13));
    return v.f;
}

// ---- targets ----
static bool rt(Rt *r, u32 w, u32 h, bool depth)
{
    if (r->t && r->w == w && r->h == h) return true;
    if (r->t) gfx_target_destroy(dev(), r->t);
    r->t = gfx_target_create(dev(), w, h, GFX_FMT_RGBA16F, depth);
    r->w = w, r->h = h;
    return r->t != NULL;
}

static bool targets(u32 w, u32 h, f32 ss)
{
    u32 sw = (u32)((f32)w * ss), sh = (u32)((f32)h * ss);
    if (sw < 16) sw = 16;
    if (sh < 16) sh = 16;
    u32 lw = (u32)((f32)w * G.layer_scale), lh = (u32)((f32)h * G.layer_scale);
    bool ok = rt(&G.layers_t, lw > 0 ? lw : 1, lh > 0 ? lh : 1, false);
    const u32 cw = G.flame_only ? G.layers_t.w : w, ch = G.flame_only ? G.layers_t.h : h;
    ok &= rt(&G.comb_t, cw, ch, false);
    for (s32 i = 0; i < NBLOOM; i++) {
        u32 d = 2u << i;
        ok &= rt(&G.bloom[i], cw / d > 0 ? cw / d : 1, ch / d > 0 ? ch / d : 1, false);
    }
    if (G.scene_t.w != sw || G.scene_t.h != sh) G.scene_clear = false;   // (a new target holds nothing: the empty scene's clear must run again)
    ok &= rt(&G.scene_t, sw, sh, true);
    G.sw = sw, G.sh = sh, G.w = w, G.h = h;
    return ok;
}

// ---- matrices (column-major), as bg.c's ----
typedef struct M4 { f32 m[16]; } M4;
static M4 m4_mul(M4 a, M4 b)
{
    M4 r;
    for (s32 c = 0; c < 4; c++)
        for (s32 rr = 0; rr < 4; rr++) {
            f32 s = 0;
            for (s32 k = 0; k < 4; k++) s += a.m[k * 4 + rr] * b.m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}
static M4 m4_persp(f32 fovy, f32 aspect, f32 n, f32 f)
{
    f32 t = 1.0F / tanf(fovy * 0.5F);
    M4 r = { { 0 } };
    r.m[0] = t / aspect, r.m[5] = t, r.m[10] = (f + n) / (n - f), r.m[11] = -1.0F, r.m[14] = 2.0F * f * n / (n - f);
    return r;
}
static M4 m4_axis(f32 x, f32 y, f32 z, f32 a)
{
    f32 l = sqrtf(x * x + y * y + z * z);
    x /= l, y /= l, z /= l;
    f32 c = cosf(a), s = sinf(a), t = 1.0F - c;
    M4 r = { { t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0, t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
               t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0, 0, 0, 0, 1 } };
    return r;
}
static M4 m4_look(f32 ex, f32 ey, f32 ez)
{
    f32 fx = -ex, fy = -ey, fz = -ez, l = sqrtf(fx * fx + fy * fy + fz * fz);
    fx /= l, fy /= l, fz /= l;
    f32 sx = fy * 0 - fz * 1, sy = fz * 0 - fx * 0, sz = fx * 1 - fy * 0;
    l = sqrtf(sx * sx + sy * sy + sz * sz);
    sx /= l, sy /= l, sz /= l;
    f32 ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
    M4 r = { { sx, ux, -fx, 0, sy, uy, -fy, 0, sz, uz, -fz, 0, 0, 0, 0, 1 } };
    r.m[12] = -(sx * ex + sy * ey + sz * ez), r.m[13] = -(ux * ex + uy * ey + uz * ez), r.m[14] = fx * ex + fy * ey + fz * ez;
    return r;
}

// ---- init ----
static bool compile_src(CgProg *p, s32 which, bool flip, const char *what)
{
    char *src = bg_glsl(which);
    if (!src) return false;
    const bool ok = cg_compile(p, src, flip, NULL, what);
    free(src);
    return ok;
}

// The pipelines (program, mode, target format): layers, combine, bloom down (RGBA16F, opaque), bloom up (RGBA16F, one-one), the
// scene's shards (RGBA16F + D32F, depth test and write) and ribbons (the same, premultiplied, test only), the grade into the canvas
// (RGBA8, opaque) and the brightness map's grade (RGBA16F, opaque): 9 in all.
bool bgg_init(void)
{
    if (G.ready) return true;
    if (!compile_src(&G.layers, 0, true, "bg layers") || !compile_src(&G.scene, 1, true, "bg scene") || !compile_src(&G.comb, 2, true, "bg combine") ||
        !compile_src(&G.down, 3, true, "bg bloom down") || !compile_src(&G.up, 4, true, "bg bloom up") || !compile_src(&G.grade, 5, false, "bg grade") ||
        !compile_src(&G.grade_lum, 5, true, "bg grade (brightness)"))
        return false;
    GfxVertexLayout *l = &G.scene.lay;
    G.scene.has_lay = true;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(BgVert);
    l->nattrs = 4;
    l->attr[0].location = 0, l->attr[0].offset = offsetof(BgVert, pos), l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[1].location = 1, l->attr[1].offset = offsetof(BgVert, nrm), l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[2].location = 2, l->attr[2].offset = offsetof(BgVert, org), l->attr[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[3].location = 3, l->attr[3].offset = offsetof(BgVert, phase), l->attr[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    const SDL_GPUTextureFormat none = SDL_GPU_TEXTUREFORMAT_INVALID, f16 = cg_fmt(GFX_FMT_RGBA16F), rgba8 = cg_fmt(GFX_FMT_RGBA8), d = gfx_gpu_depth_format();
    cg_warm(&G.layers, CG_OPAQUE, f16, none);
    cg_warm(&G.comb, CG_OPAQUE, f16, none);
    cg_warm(&G.down, CG_OPAQUE, f16, none);
    cg_warm(&G.up, CG_ONE_ONE, f16, none);
    cg_warm(&G.scene, CG_DEPTH, f16, d);
    cg_warm(&G.scene, CG_DEPTH_PREMUL, f16, d);
    cg_warm(&G.grade, CG_OPAQUE, rgba8, none);
    cg_warm(&G.grade_lum, CG_OPAQUE, f16, none);
    G.layer_scale = 0.5F;
    G.prev = G.next = G.stage = -1;
    G.ready = true;
    return true;
}

void bgg_shutdown(void)
{
    if (!G.ready) return;
    SDL_GPUDevice *d = gfx_gpu_device(dev());
    for (s32 f = 0; f < 3; f++)
        for (s32 s = 0; s < 3; s++)
            if (G.ft[f][s]) SDL_ReleaseGPUTexture(d, G.ft[f][s]);
    if (G.dummy) SDL_ReleaseGPUTexture(d, G.dummy);
    if (G.sbuf) SDL_ReleaseGPUBuffer(d, G.sbuf);
    if (G.pbuf) SDL_ReleaseGPUBuffer(d, G.pbuf);
    if (G.rb) gfx_gpu_readback_destroy(dev(), G.rb);
    Rt *all[] = { &G.layers_t, &G.scene_t, &G.comb_t, &G.lum_t };
    for (size_t i = 0; i < 4; i++)
        if (all[i]->t) gfx_target_destroy(dev(), all[i]->t);
    for (s32 i = 0; i < NBLOOM; i++)
        if (G.bloom[i].t) gfx_target_destroy(dev(), G.bloom[i].t);
    CgProg *ps[] = { &G.layers, &G.scene, &G.comb, &G.down, &G.up, &G.grade, &G.grade_lum };
    for (size_t i = 0; i < 7; i++) cg_destroy(ps[i]);
    free(G.pv), free(G.rib), free(G.half);
    memset(&G, 0, sizeof G);
}

// ---- flame textures ----
static SDL_GPUTexture *tex_rg16(s32 size)
{
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = ci.height = (Uint32)size, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(gfx_gpu_device(dev()), &ci);
    if (!t) SDL_Log("bg: flame texture %d: %s", (int)size, SDL_GetError());
    return t;
}

bool bgg_fl_busy(void) { return G.stage >= 0; }

static void fl_rotate(void)
{
    if (G.job_first) G.prev = G.next = G.stage;
    else G.prev = G.next, G.next = G.stage;
    G.stage = -1;
}

bool bgg_fl_begin(const f32 *img3, s32 size, bool first, bool sync)
{
    if (!G.ready || G.stage >= 0 || size < 1) return false;
    s32 s = 0;
    while (s == G.prev || s == G.next) s++;   // (a free slot: at most two are in use)
    const size_t per = (size_t)size * size * 2;
    if (G.half_cap < per * 3) {
        G.half = realloc(G.half, per * 3 * sizeof *G.half);
        G.half_cap = per * 3;
    }
    for (size_t i = 0; i < per * 3; i++) G.half[i] = f2h(img3[i]);
    for (s32 f = 0; f < 3; f++) {
        if (G.ft[f][s] && G.fsize[s] != size) SDL_ReleaseGPUTexture(gfx_gpu_device(dev()), G.ft[f][s]), G.ft[f][s] = NULL;
        if (!G.ft[f][s]) G.ft[f][s] = tex_rg16(size);
        if (!G.ft[f][s]) return false;
    }
    G.fsize[s] = size;
    G.stage = s, G.job_first = first, G.job_flame = 0, G.job_row = 0, G.job_size = size;
    if (sync) {
        // a screenshot run: the three renders on the spot, outside the ring's budget (one shot upload each)
        for (s32 f = 0; f < 3; f++) {
            SDL_GPUTextureRegion r;
            SDL_zero(r);
            r.texture = G.ft[f][s], r.w = r.h = (Uint32)size, r.d = 1;
            if (!gfx_gpu_upload_texture_now(dev(), &r, G.half + per * (size_t)f, per * sizeof(u16))) SDL_Log("bg: flame upload (sync) failed");
        }
        fl_rotate();
    }
    return true;
}

bool bgg_fl_pump(void)
{
    if (G.stage < 0) return true;
    const size_t row_bytes = (size_t)G.job_size * 2 * sizeof(u16);
    const size_t per = (size_t)G.job_size * G.job_size * 2;
    u32 budget = gfx_gpu_upload_remaining(dev());
    if (budget > FL_BAND_BYTES) budget = FL_BAND_BYTES;
    while (G.job_flame < 3) {
        s32 rows = (s32)(budget / row_bytes);
        if (rows > G.job_size - G.job_row) rows = G.job_size - G.job_row;
        if (rows < 1) return false;   // the frame's share is spent: the rest next frame
        SDL_GPUTextureRegion r;
        SDL_zero(r);
        r.texture = G.ft[G.job_flame][G.stage], r.y = (Uint32)G.job_row, r.w = (Uint32)G.job_size, r.h = (Uint32)rows, r.d = 1;
        const u16 *src = G.half + per * (size_t)G.job_flame + (size_t)G.job_row * (size_t)G.job_size * 2;
        if (!gfx_gpu_upload_texture(dev(), &r, src, (size_t)rows * row_bytes)) return false;
        budget -= (u32)((size_t)rows * row_bytes);
        G.job_row += rows;
        if (G.job_row >= G.job_size) G.job_flame++, G.job_row = 0;
    }
    fl_rotate();
    return true;
}

// ---- the static scene's vertex buffer: replaced when the geometry changes, uploaded in bands over the frames ----
static bool geo_differs(const BgParams *p, const BgParams *key)
{
    for (s32 i = 0; i < kBgParamCount; i++) {
        const BgParamDef *d = &kBgParams[i];
        if (d->geo && memcmp((const char *)p + d->off, (const char *)key + d->off, 4)) return true;
    }
    return false;
}

static bool geo_start(const BgParams *p)
{
    BgVert *v = NULL;
    const s32 n = bg_geom_static(p, &v);
    free(G.pv);
    G.pv = v, G.pn = n, G.pdone = 0;
    if (G.pbuf) SDL_ReleaseGPUBuffer(gfx_gpu_device(dev()), G.pbuf), G.pbuf = NULL;
    G.pend_key = *p;
    G.pending = true;
    if (n > 0) {
        SDL_GPUBufferCreateInfo ci;
        SDL_zero(ci);
        ci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        ci.size = (Uint32)n * (Uint32)sizeof(BgVert);
        G.pbuf = SDL_CreateGPUBuffer(gfx_gpu_device(dev()), &ci);
        if (!G.pbuf) {
            SDL_Log("bg: scene vertex buffer: %s", SDL_GetError());
            return false;
        }
    }
    return true;
}

// Advance the pending upload; when it is whole the new buffer replaces the drawn one.
static void geo_pump(void)
{
    if (!G.pending) return;
    const u32 total = (u32)G.pn * (u32)sizeof(BgVert);
    while (G.pdone < total) {
        u32 left = gfx_gpu_upload_remaining(dev());
        if (left > (8u << 20)) left = 8u << 20;
        left &= ~255u;
        u32 n = total - G.pdone < left ? total - G.pdone : left;
        if (!n || !gfx_gpu_upload_buffer(dev(), G.pbuf, G.pdone, (const u8 *)G.pv + G.pdone, n)) return;
        G.pdone += n;
    }
    SDL_GPUDevice *d = gfx_gpu_device(dev());
    if (G.sbuf) SDL_ReleaseGPUBuffer(d, G.sbuf);
    G.sbuf = G.pbuf, G.sn = G.pn, G.pbuf = NULL, G.pn = 0;
    free(G.pv);
    G.pv = NULL;
    G.geo_key = G.pend_key, G.have_geo = true, G.pending = false;
}

// ---- the frame ----
static SDL_GPUTexture *tex_of(const Rt *r) { return gfx_gpu_target_texture(r->t); }

static bool pass_to(const Rt *r, GfxLoadOp load, bool depth)
{
    GfxPassDesc pd = { 0 };
    pd.target = r->t;
    pd.color_load = load;
    pd.no_depth = !depth;
    if (depth) pd.depth_load = GFX_LOAD_CLEAR, pd.clear_depth = 1.0F;
    return gfx_pass_begin(dev(), &pd);
}

static void fs(const CgProg *p, CgMode m, SDL_GPUTextureFormat color, const Gpu2DBlocks *u, const CgTex *t, int nt)
{
    cg_draw(p, cg_pipeline(p, m, color, SDL_GPU_TEXTUREFORMAT_INVALID, false), u, t, nt, NULL, 3);
}

void bgg_render(const BgParams *p, f32 time, u32 fw, u32 fh)
{
    if (!G.ready || !cg_canvas()) return;
    cg_pass_end();
    G.layer_scale = p->layer_res;
    if ((f32)fh * G.layer_scale > 1080.0F) G.layer_scale = 1080.0F / (f32)fh;
    const u32 comb_was = G.comb_t.w;
    if (!targets(fw, fh, p->supersample)) return;
    const f32 t = time * p->speed, aspect = (f32)fw / (f32)fh;
    const f32 focus[2] = { p->focus_x, 1.0F - p->focus_y };
    const SDL_GPUTextureFormat f16 = cg_fmt(GFX_FMT_RGBA16F), rgba8 = cg_fmt(GFX_FMT_RGBA8);
    // the readback of an earlier frame, if it has arrived
    if (G.rb && G.lum_pending) {
        u16 *raw = malloc((size_t)BG_LUM_W * BG_LUM_H * 4 * sizeof(u16));
        if (raw && gfx_gpu_readback_poll(dev(), G.rb, raw, (u32)((size_t)BG_LUM_W * BG_LUM_H * 4 * sizeof(u16)))) {
            for (s32 y = 0; y < BG_LUM_H; y++)
                for (s32 x = 0; x < BG_LUM_W; x++) {
                    const u16 *c = raw + ((size_t)(BG_LUM_H - 1 - y) * BG_LUM_W + (size_t)x) * 4;
                    G.lum_px[y * BG_LUM_W + x] = 0.2126F * h2f(c[0]) + 0.7152F * h2f(c[1]) + 0.0722F * h2f(c[2]);
                }
            bg_lum_deliver(G.lum_px);
            G.lum_pending = false;
        }
        free(raw);
    }
    if (!G.dummy) {   // bound where a flame texture isn't there yet (the layers pass skips the flames then)
        G.dummy = tex_rg16(1);
        const u16 z[2] = { 0, 0 };
        SDL_GPUTextureRegion r;
        SDL_zero(r);
        r.texture = G.dummy, r.w = r.h = 1, r.d = 1;
        if (G.dummy) gfx_gpu_upload_texture_now(dev(), &r, z, sizeof z);
    }
    const bool reuse = p->update_every > 1 && G.have_bloom && G.comb_t.w == comb_was && (G.frame++ % (u32)p->update_every) != 0;
    if (reuse) goto grade;
    G.have_bloom = true;

    {   // 1. layers
        if (p->frac_layers > 0) bg_flames_update(p, time);
        SDL_GPUTexture *fl[6];
        for (s32 i = 0; i < 6; i++) {
            const s32 slot = i < 3 ? G.prev : G.next;
            fl[i] = slot >= 0 && G.ft[i % 3][slot] ? G.ft[i % 3][slot] : G.dummy;
        }
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 res[2] = { (f32)G.layers_t.w, (f32)G.layers_t.h }, seed = (f32)(p->seed % 97) * 1.37F;
        const f32 f3[4] = { bg_flames_xfade(), p->frac_zoom, p->frac_color, p->frac_accent };
        const f32 f1[4] = { p->frac_amt, p->frac_light, p->frac_scale, p->frac_sharp };
        const f32 f2[4] = { (f32)(bg_flames_ready() ? p->frac_layers : 0), 0, p->frac_speed, 0 };
        const f32 cl[4] = { p->cloud_amt, p->cloud_scale, p->cloud_warp, p->erase };
        cg_set(&u, &G.layers, "u_res", res, 8), cg_set(&u, &G.layers, "u_focus", focus, 8), cg_set(&u, &G.layers, "u_time", &t, 4);
        cg_set(&u, &G.layers, "u_seed", &seed, 4), cg_set(&u, &G.layers, "u_frac3", f3, 16), cg_set(&u, &G.layers, "u_frac", f1, 16);
        cg_set(&u, &G.layers, "u_frac2", f2, 16), cg_set(&u, &G.layers, "u_cloud", cl, 16);
        static const char *const kFl[6] = { "u_fl0", "u_fl1", "u_fl2", "u_fn0", "u_fn1", "u_fn2" };
        CgTex tx[6];
        for (s32 i = 0; i < 6; i++) tx[i] = (CgTex){ kFl[i], fl[i], true, false };
        if (pass_to(&G.layers_t, GFX_LOAD_DONT_CARE, false)) {
            fs(&G.layers, CG_OPAQUE, f16, &u, tx, 6);
            gfx_pass_end(dev());
        }
    }

    // 2. scene
    if (G.pending ? geo_differs(p, &G.pend_key) : !G.have_geo || geo_differs(p, &G.geo_key)) geo_start(p);   // (a new geometry mid-upload starts over)
    geo_pump();
    s32 cap = bg_geom_ribbon_cap(p);
    if (cap > G.rib_cap) G.rib = realloc(G.rib, (size_t)cap * sizeof *G.rib), G.rib_cap = cap;
    const s32 nrib = p->ribbons > 0 ? bg_geom_ribbons(p, t, G.rib, G.rib_cap) : 0;
    SDL_GPUBufferBinding rb = { 0 };
    bool rib_ok = false;
    if (nrib) rib_ok = gfx_gpu_stream_write(dev(), G.rib, (u32)nrib * (u32)sizeof(BgVert), &rb);
    const bool empty = G.sn == 0 && nrib == 0 && !G.pending;
    G.flame_only = empty;
    if (!(empty && G.scene_clear)) {
        G.scene_clear = empty;
        GfxPassDesc pd = { 0 };
        pd.target = G.scene_t.t;
        pd.color_load = GFX_LOAD_CLEAR;
        pd.depth_load = GFX_LOAD_CLEAR, pd.clear_depth = 1.0F;
        if (gfx_pass_begin(dev(), &pd)) {
            if (G.sn > 0 || nrib) {
                f32 yaw = p->sway * 0.35F * sinf(t * 0.13F), pitch = p->sway * 0.2F * sinf(t * 0.1F + 1.0F);
                f32 ex = p->cam_dist * sinf(yaw) * cosf(pitch), ey = p->cam_dist * sinf(pitch), ez = p->cam_dist * cosf(yaw) * cosf(pitch);
                M4 vp = m4_mul(m4_persp(p->fov * 0.0174533F, aspect, 0.1F, 200.0F), m4_look(ex, ey, ez));
                f32 ft = p->fan_tilt * 0.0174533F, fy = p->fan_yaw * 0.0174533F;
                M4 model = m4_axis(sinf(fy) * cosf(ft), sinf(ft), cosf(fy) * cosf(ft), p->spin * t);
                f32 la = p->light_az * 0.0174533F, le = p->light_el * 0.0174533F;
                Gpu2DBlocks u;
                gpu2d_blocks_init(&u);
                const f32 shift[2] = { focus[0] * 2.0F - 1.0F, focus[1] * 2.0F - 1.0F }, grow = 1.0F;
                const f32 cam[3] = { ex, ey, ez }, L[3] = { sinf(la) * cosf(le), sinf(le), cosf(la) * cosf(le) };
                const f32 m0[4] = { p->tone_base, p->diffuse, p->metal, p->spec }, m1[4] = { p->shininess, p->rim, p->fog, p->needle_glow };
                const f32 rr[4] = { p->rib_alpha, p->rib_edge, p->cam_dist, p->rib_tone };
                cg_set(&u, &G.scene, "u_model", model.m, 64), cg_set(&u, &G.scene, "u_vp", vp.m, 64), cg_set(&u, &G.scene, "u_shift", shift, 8);
                cg_set(&u, &G.scene, "u_time", &t, 4), cg_set(&u, &G.scene, "u_pulse", &p->pulse, 4), cg_set(&u, &G.scene, "u_grow", &grow, 4);
                cg_set(&u, &G.scene, "u_cam", cam, 12), cg_set(&u, &G.scene, "u_L", L, 12), cg_set(&u, &G.scene, "u_mat0", m0, 16);
                cg_set(&u, &G.scene, "u_mat1", m1, 16), cg_set(&u, &G.scene, "u_rib", rr, 16);
                const SDL_GPUTextureFormat d = gfx_gpu_depth_format();
                if (G.sn > 0 && G.sbuf) {
                    SDL_GPUBufferBinding sb = { G.sbuf, 0 };
                    cg_draw(&G.scene, cg_pipeline(&G.scene, CG_DEPTH, f16, d, false), &u, NULL, 0, &sb, (u32)G.sn);
                }
                if (nrib && rib_ok) cg_draw(&G.scene, cg_pipeline(&G.scene, CG_DEPTH_PREMUL, f16, d, false), &u, NULL, 0, &rb, (u32)nrib);
            }
            gfx_pass_end(dev());
        }
    }

    {   // 3. combine
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 zoom[2] = { p->zoom_bg, p->zoom_fg };
        cg_set(&u, &G.comb, "u_focus", focus, 8), cg_set(&u, &G.comb, "u_zoom", zoom, 8);
        CgTex tx[2] = { { "u_layers", tex_of(&G.layers_t), true, false }, { "u_scene", tex_of(&G.scene_t), true, false } };
        if (pass_to(&G.comb_t, GFX_LOAD_DONT_CARE, false)) {
            fs(&G.comb, CG_OPAQUE, f16, &u, tx, 2);
            gfx_pass_end(dev());
        }
    }
    // 4. bloom: down
    for (s32 i = 0; i < NBLOOM; i++) {
        const Rt *src = i ? &G.bloom[i - 1] : &G.comb_t;
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 texel[2] = { 0.5F / (f32)src->w, 0.5F / (f32)src->h }, ext = i ? 0.0F : 1.0F;
        cg_set(&u, &G.down, "u_texel", texel, 8), cg_set(&u, &G.down, "u_extract", &ext, 4), cg_set(&u, &G.down, "u_thresh", &p->bloom_thresh, 4);
        CgTex tx = { "u_src", tex_of(src), true, false };
        if (pass_to(&G.bloom[i], GFX_LOAD_DONT_CARE, false)) {
            fs(&G.down, CG_OPAQUE, f16, &u, &tx, 1);
            gfx_pass_end(dev());
        }
    }
    // ... and up (added into the level below)
    for (s32 i = NBLOOM - 1; i > 0; i--) {
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 texel[2] = { 1.0F / (f32)G.bloom[i].w, 1.0F / (f32)G.bloom[i].h };
        cg_set(&u, &G.up, "u_texel", texel, 8), cg_set(&u, &G.up, "u_gk", &p->glow_size, 4);
        CgTex tx = { "u_src", tex_of(&G.bloom[i]), true, false };
        GfxPassDesc pd = { 0 };
        pd.target = G.bloom[i - 1].t, pd.no_depth = true;   // (loads: the down chain's result is the base)
        if (gfx_pass_begin(dev(), &pd)) {
            fs(&G.up, CG_ONE_ONE, f16, &u, &tx, 1);
            gfx_pass_end(dev());
        }
    }

grade:;
    // the grade's uniforms, shared by the brightness map's pass and the canvas's
    Gpu2DBlocks ug;
    gpu2d_blocks_init(&ug);
    const f32 res[2] = { (f32)fw, (f32)fh }, post[4] = { p->exposure, p->grain, p->vignette, p->chroma };
    cg_set(&ug, &G.grade, "u_bg0", p->bg0, 12), cg_set(&ug, &G.grade, "u_bg1", p->bg1, 12), cg_set(&ug, &G.grade, "u_ink0", p->ink0, 12);
    cg_set(&ug, &G.grade, "u_ink1", p->ink1, 12), cg_set(&ug, &G.grade, "u_ink2", p->ink2, 12), cg_set(&ug, &G.grade, "u_light", p->light, 12);
    cg_set(&ug, &G.grade, "u_accent", p->accent, 12), cg_set(&ug, &G.grade, "u_post", post, 16), cg_set(&ug, &G.grade, "u_focus", focus, 8);
    cg_set(&ug, &G.grade, "u_res", res, 8), cg_set(&ug, &G.grade, "u_bloomk", &p->bloom, 4), cg_set(&ug, &G.grade, "u_bgr", &p->bg_radius, 4);
    cg_set(&ug, &G.grade, "u_time", &time, 4), cg_set(&ug, &G.grade, "u_glowink", &p->glow_ink, 4), cg_set(&ug, &G.grade, "u_fracadd", &p->frac_add, 4);
    cg_set(&ug, &G.grade, "u_glow", &p->glow, 4);
    const f32 split[4] = { p->split_amt, p->split_soft, 0.0F, 0.0F };
    cg_set(&ug, &G.grade, "u_split", split, 16), cg_set(&ug, &G.grade, "u_splitl", p->split_left, 12), cg_set(&ug, &G.grade, "u_splitr", p->split_right, 12);
    const f32 zero = 0.0F;
    cg_set(&ug, &G.grade, "u_contrast", &zero, 4);
    CgTex gtx[2] = { { "u_comb", tex_of(&G.comb_t), true, false }, { "u_bloom", tex_of(&G.bloom[0]), true, false } };
    // 6. the brightness map (before the canvas pass: its readback needs no pass open)
    if (bg_lum_wanted()) {
        if (rt(&G.lum_t, BG_LUM_W, BG_LUM_H, false) && pass_to(&G.lum_t, GFX_LOAD_DONT_CARE, false)) {
            Gpu2DBlocks ul = ug;
            const f32 lpost[4] = { p->exposure, 0.0F, p->grid_src ? 0.0F : p->vignette, 0.0F }, lc = (f32)p->grid_src;
            cg_set(&ul, &G.grade_lum, "u_post", lpost, 16), cg_set(&ul, &G.grade_lum, "u_contrast", &lc, 4);
            fs(&G.grade_lum, CG_OPAQUE, f16, &ul, gtx, 2);
            gfx_pass_end(dev());
            if (!G.rb) G.rb = gfx_gpu_readback_create(dev(), (u32)((size_t)BG_LUM_W * BG_LUM_H * 4 * sizeof(u16)));
            if (G.rb && !G.lum_pending && gfx_gpu_readback_start(dev(), G.rb, gfx_gpu_target_texture(G.lum_t.t), BG_LUM_W, BG_LUM_H, 8)) G.lum_pending = true;
        }
    }
    // 5. the grade into the canvas (its pass stays open for the rest of the select screen)
    if (cg_canvas_pass(true, 0, 0, 0)) fs(&G.grade, CG_OPAQUE, rgba8, &ug, gtx, 2);
}
#endif
