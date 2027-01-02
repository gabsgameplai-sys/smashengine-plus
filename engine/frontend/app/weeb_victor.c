// weeb_victor.c — see weeb_victor.h. WEEB TRASH's dance: the winner's taunt opening in a ping-pong on the song's beat, before a green wall.
//
// THE PLAN (once per match, a step a frame until the model is in): the winner's portrait_bake.toml spec (its yaw, bodies and props, as the
// select screen draws it), the taunt (the first candidate its motion list has), the motion's length, the opening's frames, the pace.
// THE FRAME: the fighter posed at weebv_frame_at(results tick) is drawn into a 4:3 float target (its alpha the coverage) from a front-on
// camera; the command's shader draws the wall, the shadow (the target's coverage sampled at an offset: a hard projected silhouette) and the
// fighter over them.
#include "weeb_victor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakedart.h"
#include "bakeseq.h"
#include "brawl_fighters.h"
#include "camera.h"
#include "suitdraw.h"
#include "mesh.h"
#include "sm_path.h"
#include "cssgpu.h"
#include "manifest.h"
#include "results_pool.h"

#define WV_W 960u              // the scene's target (4:3, as every night screen)
#define WV_H 720u
#define WV_BODY 40.0F          // the fighter's wait-pose height in the scene's units
#define WV_FILL 0.56F          // ... its share of the frame's height
#define WV_FEET 0.13F          // the feet's height above the frame's bottom, a share of it
#define WV_AT_X 0.17F          // where the fighter stands: right of the middle by this share of the frame's width
#define WV_FOVY 14.0F
#define WV_TOP_MAX 0.80F       // the dance's highest point: at most this share of the frame's height above the feet
#define WV_SHADOW_DX 0.150F    // the shadow: left of the fighter by this share of the frame's width ...
#define WV_SHADOW_DY 0.030F    // ... and down by this share of its height

// Fighters whose opening the share rule gets wrong: "<game>:<manifest id>" and the opening's frames (the first part of the taunt that reads
// as its move: up to its first hold or peak, looked at frame by frame in the captures).
static const struct { const char *key; f32 frames; } kOverride[] = {
    { "melee:mario", 12.0F },   // (his taunt pulses big and small three times in its first 36 frames: the first growth alone, a pulse a beat)
};

typedef struct Plan {
    bool on, ready, drew;
    u32 match, seed;
    s32 port, game, kind, costume;
    bool themed;
    char id[48];
    char spec_id[48];        // the portrait_bake.toml key ("rex:<name>" for a Brawl mod)
    BakeSpec spec;
    BakeSeqLens lens;
    f32 top, radius, head;
    f32 ext_top, ext_l, ext_r;   // the dance's extent over its opening (model units, measured at a few frames): its top, its left and right
    bool ext_ok;
    char taunt[48];
    f32 len, n;              // the taunt's length and the opening's frames
    f32 beat_ticks;          // a beat of the song, in results ticks (0: no tempo, the motion at its own pace)
    f32 ping_ticks;          // a forward pass, in results ticks
    f32 beat0_ticks;         // the song's first beat, results ticks after the song starts
    f32 pass_beats;          // the theme's victory_pass (0: chosen by the motion)
    f32 beats;               // beats a forward pass (1 or 2, or the theme's victory_pass)
    u32 tries;
} Plan;
static Plan V;
static Models *s_models;   // (weebv_pre_frame's: the draw poses the fighter)
static MeshTarget *s_tgt;

static void seq_at(BakeSeq *q, f32 frame)
{
    bake_seq_reset(q, 0);
    q->phase = BSEQ_LOOP, q->cur = BSEQ_IDLE, q->prev = -1, q->live = 1000.0F;
    q->cur_f[0] = frame, q->cur_f[1] = 0.0F, q->cur_f[2] = 0.0F, q->cur_t = frame;
}

static const char *const kTaunt[] = { "appeal_hi", "appeal_hi_r", "appeal", "appeal_r" };

static bool spec_of(const Plan *w, BakeSpec *out)
{
    const s32 cos = w->themed ? 0 : w->costume;
    if (bakedart_spec(w->game, w->spec_id, cos, out)) return true;
    static BakeSpecs specs;
    static bool tried, ok;
    if (!tried) {
        tried = true;
        char path[1100], err[160] = "";
        snprintf(path, sizeof path, "%s/css/portrait_bake.toml", sm_data_dir());
        ok = bake_specs_load(&specs, path, err, sizeof err) == 0;
        if (!ok) SDL_Log("weeb victor: %s: %s", path, err);
    }
    if (!ok) return false;
    *out = bake_spec_resolve(&specs, w->game, w->spec_id, cos);
    return true;
}

static void start_match(const FSession *s, const ThemeDef *d)
{
    memset(&V, 0, sizeof V);
    const FsState *st = &s->st;
    const s32 p = (s32)st->stats.winner;
    const MatchSlot *sl = &st->desc.slot[p];
    V.on = true, V.match = st->match_count, V.seed = st->seed;
    V.port = p, V.game = sl->game, V.kind = sl->kind, V.costume = sl->costume < 0 ? 0 : sl->costume, V.themed = (sl->flags & MSLOT_THEME) != 0;
    const Manifest *mf = s->content ? s->content->manifest : NULL;
    snprintf(V.id, sizeof V.id, "%s", mf && sl->fighter >= 0 && sl->fighter < mf->count ? mf->f[sl->fighter].id : "");
    const s32 fr = session_roster_find(s->content, V.game, V.kind);
    if (!(fr >= 0 && brawl_mod_spec_id(V.kind, s->content->roster[fr].label, V.spec_id, sizeof V.spec_id)))
        snprintf(V.spec_id, sizeof V.spec_id, "%s", V.id);
    V.beat_ticks = d->victory_bpm > 0.0F ? 3600.0F / d->victory_bpm : 0.0F;
    V.beat0_ticks = d->victory_beat * 60.0F;
    V.pass_beats = d->victory_pass;
}

// One step of the plan: false while the model imports.
static bool plan_step(Models *m)
{
    static char names[768][48];
    const s32 n = models_bake_motions(m, V.game, V.kind, V.costume, names, 768);
    if (n < 0) return false;
    V.taunt[0] = 0;
    for (u32 c = 0; c < SM_ARRAY_COUNT(kTaunt) && !V.taunt[0]; c++)
        for (s32 i = 0; i < n; i++)
            if (!strcmp(names[i], kTaunt[c])) {
                snprintf(V.taunt, sizeof V.taunt, "%s", kTaunt[c]);
                break;
            }
    if (!spec_of(&V, &V.spec)) return false;
    BakeSpec sp = V.spec;
    const char *mot = V.taunt[0] ? V.taunt : "wait";   // (a fighter without a taunt: its wait, at its own pace)
    snprintf(sp.motion, sizeof sp.motion, "%s", mot);
    sp.frame = 0.0F;
    snprintf(sp.idle, sizeof sp.idle, "%s", mot);
    sp.loop_from[BAKE_LOOP_IDLE] = 0.0F, sp.loop_to[BAKE_LOOP_IDLE] = -1.0F, sp.loop_mode[BAKE_LOOP_IDLE] = BAKE_LOOP_PINGPONG;
    sp.loop_speed[BAKE_LOOP_IDLE] = 1.0F, sp.loop_seam[BAKE_LOOP_IDLE] = 0.0F;
    sp.still_play = 0.0F;
    if (!models_victor_prepare(m, V.game, V.kind, V.costume, &sp, &V.lens, &V.top, &V.radius, &V.head)) return false;
    if (strcmp(sp.idle, mot)) SDL_Log("weeb victor: %s:%s: %s resolved to %s", kManifestGameKeys[V.game], V.id, mot, sp.idle);
    V.spec = sp;
    V.len = V.lens.len[BSEQ_IDLE];
    f32 nf = V.len * WV_PART;
    nf = nf < WV_MIN_F ? WV_MIN_F : nf > WV_MAX_F ? WV_MAX_F : nf;
    char key[80];
    snprintf(key, sizeof key, "%s:%s", kManifestGameKeys[V.game], V.id);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kOverride); i++)
        if (kOverride[i].key[0] && !strcmp(kOverride[i].key, key)) nf = kOverride[i].frames;
    if (V.len > 0.0F && nf > V.len) nf = V.len;
    V.n = nf > 1.0F ? nf : 1.0F;
    // the framing: the pose's extent at nine frames of the opening (a taunt that grows, Melee Mario's, or reaches out stays in the frame)
    V.ext_ok = false;
    for (int i = 0; i <= 8; i++) {
        BakeSeq q;
        seq_at(&q, V.n * (f32)i / 8.0F);
        f32 mn[3], mx[3], xt, zt;
        if (!models_victor_extent(m, V.game, V.kind, V.costume, &V.spec, &q, mn, mx, &xt, &zt) || mx[1] <= mn[1]) continue;
        if (!V.ext_ok) V.ext_top = mx[1], V.ext_l = mn[0], V.ext_r = mx[0], V.ext_ok = true;
        else V.ext_top = fmaxf(V.ext_top, mx[1]), V.ext_l = fminf(V.ext_l, mn[0]), V.ext_r = fmaxf(V.ext_r, mx[0]);
    }
    // the pace: a forward pass a beat or two, whichever asks the motion's playback rate nearer its own (the rate's ratio to 1, either way)
    if (V.beat_ticks > 0.0F) {
        const f32 r1 = V.n / V.beat_ticks, r2 = V.n / (2.0F * V.beat_ticks);
        const f32 d1 = r1 >= 1.0F ? r1 : 1.0F / r1, d2 = r2 >= 1.0F ? r2 : 1.0F / r2;
        V.beats = V.pass_beats > 0.0F ? V.pass_beats : d2 < d1 ? 2.0F : 1.0F;   // (the theme's victory_pass, else the nearer rate)
        V.ping_ticks = V.beat_ticks * V.beats;
    } else {
        V.beats = 0, V.ping_ticks = V.n;
    }
    SDL_Log("weeb victor: P%d %s:%s costume %d: taunt %s (%.0f frames), the opening frames 0..%.1f, a forward pass %.2f beat(s) = %.2f ticks "
            "(rate %.3f), the ping-pong's period %.2f ticks; beat %.2f ticks, first at %.2f", (int)V.port + 1, kManifestGameKeys[V.game], V.id, (int)V.costume,
            V.taunt[0] ? V.taunt : "(none: wait)", (double)V.len, (double)V.n, (double)V.beats, (double)V.ping_ticks, (double)(V.n / V.ping_ticks),
            (double)(2.0F * V.ping_ticks), (double)V.beat_ticks, (double)V.beat0_ticks);
    SDL_Log("weeb victor: the opening's extent %s: top %.2f (the wait's %.2f), x %.2f .. %.2f", V.ext_ok ? "measured" : "NOT measured", (double)V.ext_top,
            (double)V.top, (double)V.ext_l, (double)V.ext_r);
    return true;
}

f32 weebv_frame_at(u32 t)
{
    if (!V.ready || V.ping_ticks <= 0.0F) return -1.0F;
    // the song's clock: it starts at WV_SONG_AT; a forward pass starts on a beat (the first at beat0) and the turn lands on the next
    const f32 u = ((f32)t - (f32)WV_SONG_AT - V.beat0_ticks) / V.ping_ticks;
    const f32 p = u - 2.0F * floorf(u * 0.5F);   // 0..2
    return V.n * (p <= 1.0F ? p : 2.0F - p);
}

bool weebv_ready(const FSession *s) { return V.on && V.ready && V.drew && s && V.match == s->st.match_count; }

void weebv_pre_frame(Models *m, const FSession *s, const ThemeDef *d)
{
    if (!m || !s || !weebv_applies(&s->st, d)) {
        if (V.on && (!s || s->st.phase != SESSION_RESULTS)) V.on = false;
        return;
    }
    if (!V.on || V.match != s->st.match_count || V.seed != s->st.seed || V.port != (s32)s->st.stats.winner) start_match(s, d);
    if (!V.ready) {
        V.ready = plan_step(m);
        if (!V.ready) {
            if (++V.tries % 120u == 0u) SDL_Log("weeb victor: %s:%s still loading (%u frames)", kManifestGameKeys[V.game], V.id, (unsigned)V.tries);
            return;
        }
    }
    s_models = m;
}

// The fighter at results tick t into the scene's target (from inside the frame: the pass is split round it, gfx_gpu_pass_push, so the
// command's composite samples this tick's pose).
static void draw_target(u32 t)
{
    BakeSeq q;
    seq_at(&q, weebv_frame_at(t));
    // the camera: front on, the frame's height WV_BODY / WV_FILL, the feet WV_FEET up it, the fighter WV_AT_X right of the middle
    const f32 aspect = (f32)WV_W / (f32)WV_H, vh = WV_BODY / WV_FILL, vw = vh * aspect;
    f32 k = V.top > 0.0F ? WV_BODY / V.top : 1.0F;
    if (V.ext_ok && V.ext_top * k > WV_TOP_MAX * vh) k = WV_TOP_MAX * vh / V.ext_top;   // (the dance's highest point under the frame's top)
    const f32 rr = V.ext_ok ? V.ext_r * k : V.radius * k * (V.spec.nbody ? 2.0F : 1.0F), rl = V.ext_ok ? -V.ext_l * k : rr;
    if (rr + rl > 0.80F * vw) k *= 0.80F * vw / (rr + rl);   // (a very wide one: smaller)
    f32 fx = WV_AT_X * vw;
    const f32 r2 = V.ext_ok ? V.ext_r * k : rr;
    if (fx + r2 > 0.46F * vw) fx = 0.46F * vw - r2;   // (kept inside the frame's right edge)
    const f32 dist = 0.5F * vh / tanf(0.5F * WV_FOVY * 0.017453292519943295F);
    CameraPersp cp = { 0 };
    cp.at = (Vec3){ 0.0F, (0.5F - WV_FEET) * vh, 0.0F };
    cp.eye = (Vec3){ 0.0F, cp.at.y, dist };
    cp.fovy_deg = WV_FOVY;
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(&cp, aspect, 1.0F, view, proj, vp);
    const f32 mm[16] = { k, 0, 0, 0, 0, k, 0, 0, 0, 0, k, 0, fx, 0, 0, 1 };
    f32 mv[16];
    mesh_mat_mul(mv, view, mm);
    mesh_set_suppress(false), mesh_set_depth_behind(false), mesh_set_overlay(NULL), mesh_set_draw_skip(NULL, NULL, 0), mesh_set_recolor(NULL, 0);
    mesh_set_capture_tag(0), mesh_viewport_mask(NULL, 0);
    mesh_target_begin(s_tgt, 0.0F, 0.0F, 0.0F);
    suitdraw_hide_decal(true);   // (the dance shows the winner without the anime picture on their shirt; the glasses stay)
    V.drew = models_victor_draw(s_models, V.game, V.kind, V.costume, V.themed, &V.spec, &q, mv, proj, (f32)t, -1, V.port, t);
    suitdraw_hide_decal(false);
    mesh_target_end(s_tgt);
    static int dbg = -1;
    if (dbg < 0) dbg = SDL_getenv("SM_WEEBV_DBG") ? SDL_atoi(SDL_getenv("SM_WEEBV_DBG")) : 0;
    if (dbg && (dbg > 1 || t % 6u == 0u)) SDL_Log("weeb victor: results tick %u frame %.2f%s", (unsigned)t, (double)q.cur_f[0], V.drew ? "" : " (not drawn)");
}

#ifdef SM_GPU
// The wall (sage green, a faint blurred diagonal plaid: two sets of soft bands across each other and a finer thread), the shadow (the target's
// coverage at an offset, hard edged) and the fighter (the target's colour over them by its coverage).
static const char *const kGLSL =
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
    "uniform vec4 u_wall;\n"     // rgb the wall's green
    "uniform vec4 u_shadow;\n"   // rgb the shadow's, a its opacity
    "uniform vec4 u_off;\n"      // xy the shadow's offset (uv: + right, + up), z the plaid's cells across the frame's height
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec2 p = vec2(v_uv.x * 4.0 / 3.0, v_uv.y) * u_off.z;\n"
    "  float d1 = (p.x + p.y) * 6.2831853, d2 = (p.x - p.y) * 6.2831853;\n"
    "  float a = 0.5 + 0.5 * sin(d1), b = 0.5 + 0.5 * sin(d2 * 0.8 + 1.3);\n"   // two soft band sets across each other (the plaid's)
    "  float a2 = 0.5 + 0.5 * sin(d1 * 2.0 + 2.0), b2 = 0.5 + 0.5 * sin(d2 * 1.6 + 0.4);\n"   // their narrower stripes
    "  float thread = sin(d1 * 7.0) * sin(d2 * 7.0);\n"
    "  float k = 0.030 * (a - 0.5) - 0.026 * (b - 0.5) + 0.020 * (a2 * a2 * a2 - 0.31) - 0.016 * (b2 * b2 * b2 - 0.31) + 0.006 * thread;\n"
    "  vec3 c = u_wall.rgb * (1.0 + k);\n"
    "  float sh = texture(u_col, v_uv + u_off.xy).a;\n"
    "  sh = step(0.5, sh);\n"
    "  c = mix(c, u_shadow.rgb, sh * u_shadow.a);\n"
    "  vec4 f = texture(u_col, v_uv);\n"
    "  c = c * (1.0 - clamp(f.a, 0.0, 1.0)) + f.rgb;\n"
    "  o = vec4(c, 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kGLSL, false, NULL, "weeb victor")) {
        SDL_Log("weeb victor: the composite didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

bool weebv_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    if (!c || c->arg[1] != RESULTS_WEEB_DANCE_MAGIC) return false;
#ifdef SM_GPU
    if (!V.on || !V.ready || !s_models || !gpu_init()) return true;   // (not ready: the black of the screen)
    if (!s_tgt) s_tgt = mesh_target_create_float(WV_W, WV_H);
    if (!s_tgt) return true;
    draw_target(c->arg[0]);
    mesh_viewport_reset(fb_w, fb_h);
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return true;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };   // top left, top right, bottom right, bottom left
    // #8fbf9c, the player's colour; the shadow a dark green of it
    const f32 wall[4] = { 0x8f / 255.0F, 0xbf / 255.0F, 0x9c / 255.0F, 1.0F }, shadow[4] = { 0.30F, 0.45F, 0.35F, V.drew ? 0.88F : 0.0F };
    const f32 off[4] = { WV_SHADOW_DX, WV_SHADOW_DY, 7.0F, 0.0F };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16), cg_set(&u, &G.prog, "u_wall", wall, 16), cg_set(&u, &G.prog, "u_shadow", shadow, 16);
    cg_set(&u, &G.prog, "u_off", off, 16);
    CgTex t[1] = { { "u_col", (SDL_GPUTexture *)mesh_target_native(s_tgt), true, false } };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false), &u, t, 1, NULL, 6);
#else
    (void)xform;
#endif
    return true;
}

void weebv_shutdown(void)
{
    mesh_target_destroy(s_tgt);
    s_tgt = NULL;
    memset(&V, 0, sizeof V);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
