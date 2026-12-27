// nightrewind.c — the night victory screen's rewind variation (NV_REWIND; nightex.h, nightrewind.h; FRONTEND §3.10): the WHOLE match played
// backwards from the decision to its first tick, sped up, from a stationary camera framing the stage. Nothing here reaches a session.
//
// A World only steps forward, so the backwards play is built from the match log (nightrec.h) in three levels, all stepped a few ms a frame:
//   - the log's snapshots (the ring, 300 ticks apart at first, doubling as the match runs) cut the match into intervals;
//   - KEYS: for the interval the play is in (and the one before it, ahead of time) a Sim is stepped from its snapshot once, with a sim_save
//     kept every ~interval/12 ticks (a KeySet);
//   - CHUNKS: RW_C + 1 saved states of consecutive ticks, stepped from the nearest key at or before the chunk's first tick. The play
//     reads the shown tick and the one after (the draw interpolates between them, so the speed isn't a stutter) out of the current chunk;
//     the chunk before it is built while it plays (two chunks live), the play pausing (the clock, not the picture) if one isn't ready.
// Memory: 2 key sets x 12 + 2 chunks x 17 saved states (~0.9 MB each: ~52 MB) and four Sims (the two steppers, the two the draw loads).
// Speed: nightrewind_config()->speed, automatic by default: the match's length over RW_TARGET results ticks (25 s), held to 2..4x, so a
// short match plays at 2x (a minute's match: 30 s) and a long one at 4x (the whole of it, when long, doesn't fit: the results screen can
// outlast it, then the play holds a moment on the first tick and starts over).
#include "nightex.h"
#include "nightrewind.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "nightrec.h"
#include "nightvar.h"
#include "sm_assets.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define RW_W 960u
#define RW_H 720u
#define RW_C 16               // a chunk: RW_C + 1 states
#define RW_KMAX 12            // keys in a set
#define RW_SNAPS 64
#define RW_BUDGET_NS 3000000ull        // stepping a frame may take this long (while a frame is shown)
#define RW_BUDGET0_NS 8000000ull       // ...and this long while there's nothing to show yet (the start)
#define RW_TARGET 1500.0F     // results ticks the automatic speed aims the whole match at
#define RW_FADE 10.0F         // results ticks the play fades in from, and out to, black
#define RW_HOLD 40u           // results ticks held on the first tick before starting over
#define RW_FOVY 30.0F

static NrConfig s_cfg = { 0.0F, 1.0F, true };
NrConfig *nightrewind_config(void) { return &s_cfg; }

typedef struct KeySet {
    s32 iv;                  // the snapshot interval it is of (-1: free)
    u32 A, B, key;           // its snapshot tick, the next one (or the log's end), the spacing of the keys
    s32 want, n;             // keys wanted / saved (at A + i * key)
    bool started;
    u32 at;                  // the stepper's tick
    void *st[RW_KMAX];
} KeySet;

typedef struct Chunk {
    bool used;
    u32 lo;
    s32 need, n;             // states wanted / saved (tick lo + i)
    bool started;
    u32 at;
    void *st[RW_C + 1];
} Chunk;

static struct {
    bool on;                 // set up for this match
    u32 match;
    const MatchAssets *as;
    u32 t0, tlast, tmin;     // the log's first and last World tick; the first snapshot's (the play stops there)
    s32 nsnap;
    u32 snap[RW_SNAPS];
    size_t ssz;
    Sim *runk, *runc, *d0, *d1;
    KeySet ks[2];
    Chunk ch[2];             // [0] the one being played, [1] the one before it
    f32 pos;                 // the World tick shown (fractional), counting down
    f32 speed;
    u32 last_timer, hold;
    bool have_frame;         // the target holds a frame of this pass
    bool shown;              // the draw is to show (a frame, or black before the first)
    f32 fade;
    CameraPersp cam;
    f32 aspect;
    MeshTarget *col;
    // dev numbers
    f64 max_ms, sum_ms;
    u32 frames, stalls;
    s32 cur_snap_bytes;
} R;

static bool s_drew;

static u64 now_ns(void) { return SDL_GetTicksNS(); }

// --- the levels ---------------------------------------------------------------------------------------------------------

static void *buf_get(void **p)
{
    if (!*p) *p = malloc(R.ssz);
    return *p;
}

static s32 iv_of(u32 tick)
{
    s32 i = 0;
    for (s32 k = 0; k < R.nsnap; k++)
        if (R.snap[k] <= tick) i = k;
    return i;
}

static void ks_free(KeySet *k)
{
    for (s32 i = 0; i < RW_KMAX; i++) free(k->st[i]), k->st[i] = NULL;
    memset(k, 0, sizeof *k);
    k->iv = -1;
}

static void ks_init(KeySet *k, s32 iv)
{
    k->iv = iv, k->A = R.snap[iv], k->B = iv + 1 < R.nsnap ? R.snap[iv + 1] : R.tlast + 1u;
    const u32 span = k->B - k->A;
    k->key = (span + RW_KMAX - 1u) / RW_KMAX;
    if (k->key < RW_C) k->key = RW_C;
    k->want = (s32)((span + k->key - 1u) / k->key);
    if (k->want < 1) k->want = 1;
    k->n = 0, k->started = false;
}

static bool ks_done(const KeySet *k) { return k->iv >= 0 && k->n >= k->want; }

static void ks_build(KeySet *k, u64 end)
{
    if (!k->started) {
        if (!nightrec_sim_at(R.runk, k->A)) return;
        k->at = k->A, k->started = true;
    }
    while (k->n < k->want) {
        if (k->at == k->A + (u32)k->n * k->key) {
            void *b = buf_get(&k->st[k->n]);
            if (!b) return;
            sim_save(R.runk, b);
            k->n++;
            if (k->n == k->want) break;
        }
        if (now_ns() >= end) return;
        if (!nightrec_step(R.runk)) {   // past the log: the rest of the keys can't exist
            k->want = k->n;
            return;
        }
        k->at++;
    }
}

static void ch_free(Chunk *c)
{
    for (s32 i = 0; i < RW_C + 1; i++) free(c->st[i]), c->st[i] = NULL;
    memset(c, 0, sizeof *c);
}

static void ch_assign(Chunk *c, u32 lo)
{
    void *keep[RW_C + 1];
    memcpy(keep, c->st, sizeof keep);
    memset(c, 0, sizeof *c);
    memcpy(c->st, keep, sizeof keep);
    c->used = true, c->lo = lo;
    const u32 top = lo + RW_C > R.tlast ? R.tlast : lo + RW_C;
    c->need = (s32)(top - lo) + 1;
}

static bool ch_full(const Chunk *c) { return c->used && c->n >= c->need; }

static KeySet *ks_for(s32 iv)
{
    for (s32 i = 0; i < 2; i++)
        if (R.ks[i].iv == iv) return &R.ks[i];
    return NULL;
}

// Steps chunk c (its keys complete) until `end`.
static void ch_build(Chunk *c, u64 end)
{
    if (!c->started) {
        // the nearest key at or before lo, else the snapshot
        u32 best_t = 0;
        const void *best = NULL;
        for (s32 i = 0; i < 2; i++) {
            const KeySet *k = &R.ks[i];
            for (s32 j = 0; k->iv >= 0 && j < k->n; j++) {
                const u32 t = k->A + (u32)j * k->key;
                if (t <= c->lo && (!best || t > best_t)) best = k->st[j], best_t = t;
            }
        }
        const u32 snap_t = R.snap[iv_of(c->lo)];
        if (best && best_t >= snap_t) {
            sim_load(R.runc, best);
            c->at = best_t;
        } else {
            if (!nightrec_sim_at(R.runc, snap_t)) return;
            c->at = snap_t;
        }
        c->started = true;
    }
    while (c->n < c->need) {
        if (c->at >= c->lo) {
            void *b = buf_get(&c->st[c->n]);
            if (!b) return;
            sim_save(R.runc, b);
            c->n++;
            if (c->n >= c->need) break;
        }
        if (now_ns() >= end) return;
        if (!nightrec_step(R.runc)) {
            c->need = c->n;
            return;
        }
        c->at++;
    }
}

static void free_all(void)
{
    for (s32 i = 0; i < 2; i++) ks_free(&R.ks[i]), ch_free(&R.ch[i]);
    free(R.runk), free(R.runc), free(R.d0), free(R.d1);
    mesh_target_destroy(R.col);
    memset(&R, 0, sizeof R);
}

static f32 auto_speed(u32 len)
{
    const f32 sp = (f32)len / RW_TARGET;
    return sp < 2.0F ? 2.0F : sp > 4.0F ? 4.0F : sp;
}

f32 nightrewind_speed_now(u32 *len_out)
{
    const u32 len = nightrec_len();
    if (len_out) *len_out = len;
    return s_cfg.speed > 0.0F ? s_cfg.speed : auto_speed(len);
}

// --- the play -----------------------------------------------------------------------------------------------------------

static bool setup(Models *m, const FSession *s)
{
    (void)m;
    free_all();
    const MatchAssets *as = fsession_match_assets(s);
    if (!as || !as->stage_game) return false;
    R.as = as, R.match = s->st.match_count;
    R.t0 = nightrec_t0();
    const u32 len = nightrec_len();
    if (len < 2) return false;
    R.tlast = R.t0 + len - 1u;
    R.nsnap = nightrec_snapshots(R.snap, RW_SNAPS);
    if (R.nsnap < 1) return false;
    R.tmin = R.snap[0];
    R.runk = calloc(1, sizeof(Sim)), R.runc = calloc(1, sizeof(Sim)), R.d0 = calloc(1, sizeof(Sim)), R.d1 = calloc(1, sizeof(Sim));
    if (!R.runk || !R.runc || !R.d0 || !R.d1) return false;
    // each Sim initialised on the match (the snapshot's own load): the state size is fixed once it has
    if (!nightrec_sim_at(R.runk, R.snap[0]) || !nightrec_sim_at(R.runc, R.snap[0]) || !nightrec_sim_at(R.d0, R.snap[0]) || !nightrec_sim_at(R.d1, R.snap[0])) return false;
    R.ssz = sim_state_size(R.runk);
    for (s32 i = 0; i < 2; i++) R.ks[i].iv = -1;
    R.speed = nightrewind_speed_now(NULL);
    R.pos = (f32)R.tlast;
    R.last_timer = s->st.timer;
    // the camera: stationary, on the stage's middle with its collision's top (the floor, the fighters' ground) a third of the way up from the
    // bottom, far enough to take in its width (about the games' own view of a stage: the whole of the platform, a little sky)
    const StageRect *b = &as->stage.bounds;
    const f32 hw = b->right > b->left ? 0.5F * (b->right - b->left) : 100.0F;
    const f32 cx = b->right > b->left ? 0.5F * (b->left + b->right) : 0.0F, cy = (b->top > b->bottom ? b->top : 0.0F) + 0.18F * hw;
    R.aspect = (f32)RW_W / (f32)RW_H;
    const f32 th = tanf(RW_FOVY * 0.5F * 0.017453292519943295F);
    const f32 dist = hw * 1.05F / (th * R.aspect) * (s_cfg.zoom > 0.1F ? s_cfg.zoom : 1.0F);
    R.cam.at = (Vec3){ cx, cy, 0.0F }, R.cam.eye = (Vec3){ cx, cy, dist }, R.cam.fovy_deg = RW_FOVY;
    R.on = true;
    SDL_Log("nightrewind: match %u, ticks %u..%u, %d snapshots (first %u), %.2fx, %.1f s of results; state %zu bytes; camera on (%.1f, %.1f) %.1f away, stage %.0f wide, %.0f tall",
            (unsigned)R.match, (unsigned)R.t0, (unsigned)R.tlast, (int)R.nsnap, (unsigned)R.tmin, (double)R.speed, (double)((f32)len / R.speed / 60.0F), R.ssz, (double)cx,
            (double)cy, (double)dist, (double)(2.0F * hw), (double)(b->top - b->bottom));
    return true;
}

static u32 chunk_lo(u32 tick) { return R.tmin + ((tick - R.tmin) / RW_C) * RW_C; }

// The chunk holding tick (full), or NULL.
static Chunk *chunk_ready(u32 tick)
{
    const u32 lo = chunk_lo(tick);
    for (s32 i = 0; i < 2; i++)
        if (R.ch[i].used && R.ch[i].lo == lo && ch_full(&R.ch[i])) return &R.ch[i];
    return NULL;
}

// The stepping of a frame: what the play needs now, in order: the keys of the current interval, the current chunk, the one before it, the
// keys of the interval before.
static void work(u32 tick, u64 end)
{
    const u32 lo = chunk_lo(tick);
    // the chunks: [0] the current, [1] the one before it
    if (!(R.ch[0].used && R.ch[0].lo == lo)) {
        if (R.ch[1].used && R.ch[1].lo == lo) {   // the next one has become the current
            Chunk t = R.ch[0];
            R.ch[0] = R.ch[1], R.ch[1] = t;
            R.ch[1].used = false;
        } else ch_assign(&R.ch[0], lo);
    }
    if (lo > R.tmin) {
        if (!(R.ch[1].used && R.ch[1].lo == lo - RW_C)) ch_assign(&R.ch[1], lo - RW_C);
    } else R.ch[1].used = false;
    // the key sets of the intervals of the chunks (the current one's lo, the one before)
    const s32 ivc = iv_of(lo), want[2] = { ivc, ivc > 0 ? ivc - 1 : -1 };
    for (s32 w = 0; w < 2; w++) {
        if (want[w] < 0 || ks_for(want[w])) continue;
        for (s32 i = 0; i < 2; i++)
            if (R.ks[i].iv != want[0] && R.ks[i].iv != want[1]) {
                ks_init(&R.ks[i], want[w]);
                break;
            }
    }
    KeySet *kc = ks_for(ivc);
    if (kc && !ks_done(kc)) ks_build(kc, end);
    if (kc && ks_done(kc) && R.ch[0].used && !ch_full(&R.ch[0])) ch_build(&R.ch[0], end);
    if (R.ch[1].used && !ch_full(&R.ch[1])) {
        KeySet *kn = ks_for(iv_of(R.ch[1].lo));
        if (kn && ks_done(kn)) ch_build(&R.ch[1], end);
    }
    KeySet *kp = want[1] >= 0 ? ks_for(want[1]) : NULL;
    if (kp && !ks_done(kp)) ks_build(kp, end);
}

static f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }

static size_t mem_bytes(void)
{
    size_t n = 4u * sizeof(Sim);
    for (s32 i = 0; i < 2; i++)
        for (s32 j = 0; j < RW_KMAX; j++) n += R.ks[i].st[j] ? R.ssz : 0u;
    for (s32 i = 0; i < 2; i++)
        for (s32 j = 0; j < RW_C + 1; j++) n += R.ch[i].st[j] ? R.ssz : 0u;
    return n;
}

void nightrewind_pre_frame(Models *m, const FSession *s)
{
    s_drew = false;
    const bool act = m && s && s->st.phase == SESSION_RESULTS && session_night(&s->st) && nightvar_pick(s) == NV_REWIND && nightrec_ready(s);
    if (!act) {
        if (R.on || R.ssz) free_all();
        return;
    }
    if (!R.on || R.match != s->st.match_count || R.as != fsession_match_assets(s)) {
        if (!setup(m, s)) {
            free_all();
            return;
        }
    }
    const u64 t_in = now_ns();
    R.speed = nightrewind_speed_now(NULL);
    const u32 dt = s->st.timer > R.last_timer ? s->st.timer - R.last_timer : 0u;
    R.last_timer = s->st.timer;
    if (R.hold > 0) {   // held on the first tick: then starts over (black until the last chunk is built again)
        R.hold = R.hold > dt ? R.hold - dt : 0u;
        if (!R.hold) R.pos = (f32)R.tlast, R.have_frame = false;
    }
    // the clock: down by speed per results tick; where the chunk for the new place isn't built the clock waits (the picture stays)
    f32 npos = R.pos;
    if (!R.hold && R.have_frame) npos = R.pos - R.speed * (f32)dt;
    if (npos < (f32)R.tmin) npos = (f32)R.tmin;
    work((u32)floorf(npos), now_ns() + (R.have_frame ? RW_BUDGET_NS : RW_BUDGET0_NS));
    bool redraw = false;
    if (chunk_ready((u32)floorf(npos))) {
        redraw = !R.have_frame || npos != R.pos;
        R.pos = npos;
        if (R.pos <= (f32)R.tmin && !R.hold) R.hold = RW_HOLD;
    } else if (R.have_frame) R.stalls++;
    if (!R.col) R.col = mesh_target_create_float(RW_W, RW_H);
    if (!R.col) return;
    if (redraw) {
        u32 base = (u32)floorf(R.pos);
        if (base < R.tmin) base = R.tmin;
        if (base > R.tlast) base = R.tlast;
        const f32 frac = R.pos - (f32)base;
        const Chunk *c = chunk_ready(base);
        const u32 idx = base - c->lo;
        sim_load(R.d0, c->st[idx]);
        const World *world = &R.d0->world, *prev = NULL;
        f32 alpha = 0.0F;
        if (base < R.tlast && idx + 1u < (u32)c->n) {
            sim_load(R.d1, c->st[idx + 1u]);
            prev = &R.d0->world, world = &R.d1->world, alpha = frac;
        }
        mesh_target_begin(R.col, 0.0F, 0.0F, 0.0F);
        const bool drew = models_draw_scene_world(m, s, world, prev, alpha, &R.cam, R.aspect, RW_W, RW_H, 0);
        mesh_target_end(R.col);
        if (drew) R.have_frame = true;
    }
    // the fade: in over the first ticks, out over the last (or the hold's end)
    if (!R.have_frame) R.fade = 0.0F;
    else {
        const f32 span = RW_FADE * R.speed;
        const f32 fout = R.hold > 0 ? (f32)R.hold / RW_FADE : (R.pos - (f32)R.tmin) / span;
        R.fade = clamp01(fminf((float)((f32)R.tlast - R.pos) / span, fout));
    }
    s_drew = true;
    const f64 ms = (f64)(now_ns() - t_in) * 1e-6;
    R.frames++, R.sum_ms += ms;
    if (R.frames > 1 && ms > R.max_ms) R.max_ms = ms;   // (the first frame's: the set-up, four Sims and the target, logged apart)
    if (R.frames == 1) SDL_Log("nightrewind: first frame (set-up) %.2f ms", ms);
    if (getenv("SM_RW_TRACE") && R.frames % 30 == 1) {
        const u32 shown = (u32)floorf(R.pos);
        const f32 *pc = nightrec_pct(shown);
        SDL_Log("nightrewind: trace results t %u shown World tick %u (of %u..%u, pos %.2f) pct %.0f %.0f %.0f %.0f fade %.2f hold %u frame %.2f ms (max %.2f, mean %.2f) stalls %u mem %.1f MB",
                (unsigned)s->st.timer, (unsigned)shown, (unsigned)R.tmin, (unsigned)R.tlast, (double)R.pos, pc ? (double)pc[0] : -1.0, pc ? (double)pc[1] : -1.0,
                pc ? (double)pc[2] : -1.0, pc ? (double)pc[3] : -1.0, (double)R.fade, (unsigned)R.hold, ms, R.max_ms, R.sum_ms / (f64)R.frames, (unsigned)R.stalls,
                (double)mem_bytes() / 1048576.0);
    }
}

bool nightrewind_showing(void) { return s_drew; }

#ifdef SM_GPU
static const char *const kCompGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_a;\n"
    "uniform vec4 u_b;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  int i = gl_VertexID == 0 || gl_VertexID == 3 ? 0 : gl_VertexID == 1 ? 1 : gl_VertexID == 2 || gl_VertexID == 4 ? 2 : 3;\n"
    "  vec2 p = i == 0 ? u_a.xy : i == 1 ? u_a.zw : i == 2 ? u_b.xy : u_b.zw;\n"
    "  v_uv = vec2(i == 1 || i == 2 ? 1.0 : 0.0, i >= 2 ? 0.0 : 1.0);\n"
    "  gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_col;\n"
    "uniform vec4 u_p;\n"   // fade, the look (1: on), the target's height in texels
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec3 c = texture(u_col, v_uv).rgb;\n"
    "  if (u_p.y > 0.5) {\n"
    "    float l = dot(c, vec3(0.299, 0.587, 0.114));\n"
    "    c = mix(c, vec3(l), 0.22) * vec3(0.96, 1.0, 1.05);\n"               // a little desaturated, a cool tint
    "    c *= 1.0 - 0.07 * (0.5 + 0.5 * sin(v_uv.y * u_p.z * 1.5707963));\n"   // light scanlines (a dark row every 4 texels)
    "    vec2 q = v_uv * 2.0 - 1.0;\n"
    "    c *= 1.0 - 0.16 * dot(q, q) * 0.5;\n"                                // a vignette
    "  }\n"
    "  o = vec4(c * u_p.x, 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg comp; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.comp, kCompGLSL, false, NULL, "night rewind")) {
        SDL_Log("nightrewind: the composite didn't build");
        return false;
    }
    cg_warm(&G.comp, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.comp, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightrewind_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!s_drew || !R.col || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };   // top left, top right, bottom right, bottom left
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 p[4] = { R.fade, s_cfg.look ? 1.0F : 0.0F, (f32)RW_H, 0.0F };
    cg_set(&u, &G.comp, "u_a", qa, 16), cg_set(&u, &G.comp, "u_b", qb, 16), cg_set(&u, &G.comp, "u_p", p, 16);
    CgTex t[1] = { { "u_col", (SDL_GPUTexture *)mesh_target_native(R.col), true, false } };
    cg_draw(&G.comp, cg_pipeline(&G.comp, CG_OPAQUE, cf, df, false), &u, t, 1, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void nightrewind_shutdown(void)
{
    free_all();
    s_drew = false;
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.comp);
    memset(&G, 0, sizeof G);
#endif
}
