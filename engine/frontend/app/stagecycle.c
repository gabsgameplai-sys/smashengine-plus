// stagecycle.c — a stage cycle's picture: the hex wipe between two stages and the camera carried across (stagecycle.h).
#include "stagecycle.h"
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "gfx.h"
#include "sm_cycle.h"
#include "sm_assets.h"
#include "sm_sim.h"
#ifdef SM_GPU
#include "css/cssgpu.h"
#endif

static struct {
    Sim *kept;          // the Sim one tick before the last swap (its World and its assets pointer: the old stage's)
    u32 swaps;          // the World's swap count it was kept for
    u32 kept_tick;      // its World's tick
    bool have;
    CameraPersp last;   // the last frame's camera outside a blend, canonical units
    bool last_ok;
    CameraPersp from;   // the blend's start (last, moved by the swap's offset)
    bool from_ok;
    s32 wipe, blend;    // lengths, ticks
} C;

static s32 env_ticks(const char *name, s32 def)
{
    const char *v = SDL_getenv(name);
    const s32 n = v ? atoi(v) : def;
    return n >= 0 && n <= 600 ? n : def;
}

void stagecycle_reset(void)
{
    C.have = C.last_ok = C.from_ok = false;
    C.swaps = 0;
}

static f32 smooth(f32 x)
{
    x = x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x;
    return x * x * (3.0F - 2.0F * x);
}

bool stagecycle_frame(const FSession *s, const Sim *prev, f32 alpha, StageCycleFrame *out)
{
    memset(out, 0, sizeof *out);
    if (!C.wipe && !C.blend) C.wipe = env_ticks("SM_CYCLE_WIPE", SC_WIPE_TICKS), C.blend = env_ticks("SM_CYCLE_BLEND", SC_BLEND_TICKS);
    if (!s || s->st.phase != SESSION_MATCH) {
        stagecycle_reset();
        return false;
    }
    const World *w = &s->sim.world;
    const CycleState *cy = &w->cycle;
    if (!cy->on || !cy->swaps) {
        C.have = C.from_ok = false;
        C.swaps = 0;
        return false;
    }
    if (cy->swaps != C.swaps) {   // a swap since the last frame (or a seek): keep the World before it, when the previous tick's is it
        C.have = false;
        C.from_ok = false;
        if (prev && prev->world.cycle.on && prev->world.cycle.swaps + 1 == cy->swaps && prev->world.cycle.at == cy->from && prev->world.tick + 1 == cy->last_swap &&
            w->tick >= cy->last_swap) {
            if (!C.kept) C.kept = malloc(sizeof *C.kept);
            if (C.kept) {
                memcpy(C.kept, prev, sizeof *C.kept);
                C.kept_tick = prev->world.tick;
                C.have = true;
            }
            if (C.last_ok) {   // the camera of the frame before, carried by the swap's offset
                C.from = C.last;
                C.from.eye.x += cy->dx, C.from.eye.y += cy->dy, C.from.at.x += cy->dx, C.from.at.y += cy->dy;
                C.from_ok = true;
            }
        }
        C.swaps = cy->swaps;
    }
    const f32 el = (f32)(w->tick - cy->last_swap) + alpha;   // (ticks shown since the new stage's first)
    const MatchDesc *d = &s->st.desc;
    if (C.have && C.wipe > 0 && el < (f32)C.wipe && cy->from < d->cycle.n) {
        // the old stage's moving parts at rest from its last tick, its time-driven layers (SSB64's clocked parts) running on
        C.kept->world.tick = C.kept_tick + (u32)(el > 0.0F ? el : 0.0F);
        out->wipe = true;
        out->t = el / (f32)C.wipe;
        out->old = &C.kept->world;
        out->old_si = d->cycle.stage[cy->from];
        const MatchAssets *oa = C.kept->assets;
        out->old_scale = oa && oa->stage_game ? sm_game_scale(oa, oa->stage_game, w->rules.xg_size) : 1.0F;
        out->d = (Vec2){ cy->dx, cy->dy };
    }
    if (C.from_ok && C.blend > 0 && el < (f32)C.blend) {
        out->blend = true;
        out->b = smooth(el / (f32)C.blend);
        out->from = C.from;
    }
    return out->wipe || out->blend;
}

void stagecycle_camera(const StageCycleFrame *f, f32 sc, CameraPersp *cp)
{
    const f32 k = sc > 0.0F ? sc : 1.0F;
    if (f && f->blend) {
        const f32 b = f->b, ib = 1.0F - b;
        CameraPersp r = *cp;
        r.eye.x = (f->from.eye.x * ib + cp->eye.x * k * b) / k, r.eye.y = (f->from.eye.y * ib + cp->eye.y * k * b) / k;
        r.eye.z = (f->from.eye.z * ib + cp->eye.z * k * b) / k;
        r.at.x = (f->from.at.x * ib + cp->at.x * k * b) / k, r.at.y = (f->from.at.y * ib + cp->at.y * k * b) / k;
        r.at.z = (f->from.at.z * ib + cp->at.z * k * b) / k;
        r.fovy_deg = f->from.fovy_deg * ib + cp->fovy_deg * b;
        *cp = r;
    }
    // remembered in canonical units (the blend's end is the new camera: a swap during a blend starts from what was shown)
    C.last = *cp;
    C.last.eye.x *= k, C.last.eye.y *= k, C.last.eye.z *= k;
    C.last.at.x *= k, C.last.at.y *= k, C.last.at.z *= k;
    C.last_ok = true;
}

#ifdef SM_GPU
// The capture outside the holes. The lattice: pointy hexagons of circumradius u_k.z (screen-height units), rows tilted 10 degrees as the
// select screen's grid; a cell's hole opens from its middle once the wave (left to right: the cell's x over the width, x 0.55) reaches it
// and grows over 0.45 of the wipe to 1.35 times the cell (smoothstep), as css/cssview.c reveal_holes. A pixel is in a hole when any of the
// nine nearest cells' holes covers it.
static const char *const kWipeGLSL =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec4 u_k;   // t, aspect, R, -\n"
    "layout(location = 0) out vec4 o;\n"
    "float hexd(vec2 q, float r) { q = abs(q); return max(q.x, 0.5 * q.x + 0.8660254 * q.y) / r; }\n"
    "void main() {\n"
    "  float t = u_k.x, asp = u_k.y, R = u_k.z, r = R * 0.8660254;\n"
    "  vec2 p = vec2(v_uv.x * asp, v_uv.y);\n"
    "  float cs = 0.9848078, sn = 0.1736482;\n"   // (10 degrees)
    "  vec2 q = vec2(cs * p.x + sn * p.y, -sn * p.x + cs * p.y);\n"
    "  float rowh = 1.5 * R, colw = 2.0 * r;\n"
    "  float row0 = floor(q.y / rowh + 0.5);\n"
    "  bool hole = false;\n"
    "  for (int dr = -1; dr <= 1; dr++) {\n"
    "    float row = row0 + float(dr);\n"
    "    float off = mod(row, 2.0) * r;\n"
    "    float col0 = floor((q.x - off) / colw + 0.5);\n"
    "    for (int dc = -1; dc <= 1; dc++) {\n"
    "      vec2 c = vec2((col0 + float(dc)) * colw + off, row * rowh);\n"
    "      vec2 cw = vec2(cs * c.x - sn * c.y, sn * c.x + cs * c.y);\n"   // (the cell's middle on the screen: its wave)
    "      float thr = clamp(cw.x / asp, 0.0, 1.0) * 0.55;\n"
    "      float pr = clamp((t - thr) / 0.45, 0.0, 1.0), e = pr * pr * (3.0 - 2.0 * pr);\n"
    "      if (e > 0.0 && hexd(q - c, r) <= e * 1.35) hole = true;\n"
    "    }\n"
    "  }\n"
    "  if (hole) discard;\n"
    "  o = vec4(texture(u_src, vec2(v_uv.x, 1.0 - v_uv.y)).rgb, 1.0);\n"
    "  gl_FragDepth = 1.0;\n"
    "}\n"
    "#endif\n";

static CgProg s_prog;
static s32 s_ready;   // 0 not tried, 1 built, -1 failed
#endif

#ifdef SM_GPU
static void reopen_screen(GfxDevice *dev, bool clear_depth)
{
    GfxPassDesc pd = { 0 };
    pd.depth_load = clear_depth ? GFX_LOAD_CLEAR : GFX_LOAD_LOAD;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    gfx_pass_begin(dev, &pd);
}
#endif

bool stagecycle_capture_begin(void)
{
#ifdef SM_GPU
    GfxDevice *dev = gfx_backend_is_gl() ? NULL : cg_dev();
    if (!dev) return false;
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

void stagecycle_capture_end(void)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (!dev) return;
    gfx_pass_end(dev);
    gfx_gpu_screen_capture_end(dev);
    reopen_screen(dev, false);
#endif
}

bool stagecycle_composite(f32 t, u32 w, u32 h)
{
#ifdef SM_GPU
    if (gfx_backend_is_gl() || !w || !h) return false;
    GfxDevice *dev = cg_dev();
    if (!dev) return false;
    if (!s_ready) {
        s_ready = cg_init() && cg_compile(&s_prog, kWipeGLSL, false, NULL, "stage cycle wipe") ? 1 : -1;
        if (s_ready < 0) SDL_Log("stagecycle: the wipe's shader didn't build; the stages cut");
    }
    if (s_ready < 0) return false;
    SDL_GPUTexture *cap = gfx_gpu_screen_capture(dev, NULL, NULL);
    SDL_GPUTextureFormat cf, df;
    const bool fm = cap && gfx_gpu_pass_formats(dev, &cf, &df);
    if (!fm) return false;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 k[4] = { t, (f32)w / (f32)h, 0.085F, 0.0F };
    cg_set(&u, &s_prog, "u_k", k, 16);
    CgTex tx = { "u_src", cap, true, false };
    return cg_draw(&s_prog, cg_pipeline(&s_prog, CG_DEPTH_ALWAYS, cf, df, true), &u, &tx, 1, NULL, 3);
#else
    (void)t, (void)w, (void)h;
    return false;
#endif
}
