// nightflat.c — see nightflat.h. The flat variation: the match's windows (the scenes' picks, nightscene_window, else the match's last seconds)
// replayed at normal speed from the match log (nightrec.h), straight on to the stage with no perspective (models_set_ortho) and the stage
// without its background (the void's split, nightvoid_stage_split: the game's background passes, the geometry class, the void's per-stage
// table); into a target, blitted over black by the night picture command. The frame is fixed for the whole show: the stage's collision
// bounds and where the fighters went in the windows, with a margin.
#include "nightbeat.h"
#include "nightflat.h"
#include "nightex.h"
#include "nightrec.h"
#include "nightscene.h"
#include "nightvar.h"
#include "nightvoid.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_player.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define NF_W 960u
#define NF_H 720u
#define NF_FADE 8u        // results ticks: each window fades in from black and out to it
#define NF_MAX_WIN NS_MAX_SCENES
#define NF_MIN_LEN 90u    // World ticks: a shorter window is lengthened
#define NF_SAMPLES 2048   // fighter positions the frame is measured from

static NfConfig s_cfg;
static bool s_cfg_init;

void nightflat_defaults(NfConfig *c)
{
    memset(c, 0, sizeof *c);
    c->zoom = 1.0F, c->margin = 0.12F, c->fighters = true;
}

NfConfig *nightflat_config(void)
{
    if (!s_cfg_init) s_cfg_init = true, nightflat_defaults(&s_cfg);
    return &s_cfg;
}

typedef struct Win { u32 start, end; } Win;

static struct {
    Win w[NF_MAX_WIN];
    s32 nw;
    u32 match, seed;
    bool picked, framed;
    f32 ctr[2], half;     // the frame: its middle and half height, stage units
    f32 hw;               // the stage's half width (its collision bounds')
    Sim *cur;
    s32 cur_win;
    u32 at;
    MeshTarget *col;
    bool drew;
    f32 fade;
    char key[64];
    s32 logged_win;
    u32 logged_match;
} D = { .cur_win = -1, .logged_win = -1 };

bool nightflat_showing(void) { return D.drew; }

static void pick_windows(const FSession *s)
{
    D.nw = 0;
    const u32 t0 = nightrec_t0(), end = t0 + nightrec_len();
    const s32 np = nightscene_planned();
    for (s32 i = 0; i < np && D.nw < NF_MAX_WIN; i++) {
        NsWindow w;
        if (nightscene_window(i, &w)) D.w[D.nw++] = (Win){ w.start, w.end };
    }
    if (!D.nw) {
        const u32 dec = s->st.kills.decided_tick && s->st.kills.decided_tick < end ? s->st.kills.decided_tick : end;
        D.w[D.nw++] = (Win){ dec > t0 + 300u ? dec - 300u : t0, dec };
    }
    for (s32 i = 0; i < D.nw; i++) {
        Win *w = &D.w[i];
        if (w->start < t0) w->start = t0;
        if (w->end > end) w->end = end;
        if (w->end < w->start + NF_MIN_LEN) w->end = w->start + NF_MIN_LEN < end ? w->start + NF_MIN_LEN : end;
    }
    D.picked = true, D.framed = false, D.match = s->st.match_count, D.seed = s->st.seed;
}

// A body's middle in the stage's units (as nightscene.c body_centre); false: none, or past the blast lines.
static bool body(const World *w, s32 port, f32 out[2])
{
    const Entity *e = port >= 0 && port < SESSION_MAX_PLAYERS ? player_active_c(w, port) : NULL;
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !as->stage_game) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    const f32 k = sm_game_scale(as, e->game, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    out[0] = e->posture.pos.x * k, out[1] = (e->posture.pos.y + 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom)) * k;
    const StageRect *b = &as->stage.blast;
    return b->right > b->left ? out[0] > b->left && out[0] < b->right && out[1] > b->bottom && out[1] < b->top : true;
}

static bool seek(s32 i, u32 want)
{
    if (!D.cur) D.cur = calloc(1, sizeof(Sim));
    if (!D.cur) return false;
    if (D.cur_win != i || D.at > want) {
        if (!nightrec_sim_at(D.cur, D.w[i].start)) return D.cur_win = -1, false;
        D.cur_win = i, D.at = D.w[i].start;
    }
    while (D.at < want) {
        if (!nightrec_step(D.cur)) return false;
        D.at++;
    }
    return true;
}

static int cmpf(const void *a, const void *b) { return *(const f32 *)a < *(const f32 *)b ? -1 : *(const f32 *)a > *(const f32 *)b; }

// The frame: the stage's collision bounds across (widened to where the fighters mostly were, their 5th..95th percentiles of x over every window),
// a margin round it, the height from the width (the target's aspect) unless the bounds are taller; the bounds' middle a little
// below its centre (the room above for the fighters' jumps). The fighters' heights don't widen it (a recovery from far below would make
// everyone tiny).
static bool frame(void)
{
    const MatchAssets *as = nightrec_assets();
    if (!as || !as->stage_game) return false;
    const StageRect *b = &as->stage.bounds;
    const bool hb = b->right > b->left;
    f32 x0 = hb ? b->left : -100.0F, x1 = hb ? b->right : 100.0F, y0 = hb ? b->bottom : -20.0F, y1 = hb ? b->top : 20.0F;
    D.hw = 0.5F * (x1 - x0);
    if (nightflat_config()->fighters) {
        static f32 xs[NF_SAMPLES];
        s32 n = 0;
        for (s32 i = 0; i < D.nw; i++)
            for (u32 t = D.w[i].start; t < D.w[i].end && n < NF_SAMPLES; t += 3u) {
                if (!seek(i, t)) break;
                for (s32 p = 0; p < SESSION_MAX_PLAYERS && n < NF_SAMPLES; p++) {
                    f32 c[2];
                    if (body(&D.cur->world, p, c)) xs[n++] = c[0];
                }
            }
        if (n >= 8) {
            qsort(xs, (size_t)n, sizeof xs[0], cmpf);
            const s32 lo = n / 20, hi = n - 1 - n / 20;
            x0 = SDL_min(x0, xs[lo]), x1 = SDL_max(x1, xs[hi]);
        }
        D.cur_win = -1;
    }
    const NfConfig *c = nightflat_config();
    const f32 aspect = (f32)NF_W / (f32)NF_H, m = 1.0F + 2.0F * c->margin;
    const f32 hx = 0.5F * (x1 - x0) * m, hy = 0.5F * (y1 - y0) * m;
    D.half = SDL_max(hy, hx / aspect) / (c->zoom > 0.05F ? c->zoom : 0.05F);
    D.ctr[0] = 0.5F * (x0 + x1), D.ctr[1] = 0.5F * (y0 + y1) + 0.15F * D.half;
    D.framed = true;
    return true;
}

void nightflat_pre_frame(Models *m, const FSession *s)
{
    D.drew = false;
    if (!m || !s || s->st.phase != SESSION_RESULTS || !session_night(&s->st) || !nightrec_ready(s) || nightvar_pick(s) != NV_FLAT) return;
    if (!D.picked || D.match != s->st.match_count || D.seed != s->st.seed) pick_windows(s), D.cur_win = -1;
    if (!D.nw || (!D.framed && !frame())) return;
    char key[64];
    if (models_stage_key(s->content, s->st.desc.stage, key, sizeof key) && strcmp(key, D.key)) snprintf(D.key, sizeof D.key, "%s", key), models_stage_split_reset();
    // the window on show: one World tick a results tick, the windows one after another, looping
    u32 total = 0;
    for (s32 i = 0; i < D.nw; i++) total += D.w[i].end - D.w[i].start;
    f32 dur[NF_MAX_WIN];
    for (s32 i = 0; i < D.nw; i++) dur[i] = (f32)(D.w[i].end - D.w[i].start);
    u32 x = (u32)nightbeat_warp(NB_KEY_WINDOWS, (f32)s->st.timer, dur, D.nw) % (total ? total : 1u);   // (the windows' cuts on the jingle's cue beats: nightbeat.h)
    s32 wi = 0;
    for (; wi < D.nw - 1 && x >= D.w[wi].end - D.w[wi].start; wi++) x -= D.w[wi].end - D.w[wi].start;
    const u32 len = D.w[wi].end - D.w[wi].start;
    if (!seek(wi, D.w[wi].start + x)) return;
    const MatchAssets *as = nightrec_assets();
    if (!as || as != fsession_match_assets(s)) return;
    // straight on: the eye far in front of the frame's middle (the depth range is the ortho's, so the distance only has to clear the stage)
    CameraPersp cam = { { D.ctr[0], D.ctr[1], 4000.0F }, { D.ctr[0], D.ctr[1], 0.0F }, 30.0F };
    if (!D.col) D.col = mesh_target_create(NF_W, NF_H);
    if (!D.col) return;
    ModelsSplit sp;
    nightvoid_stage_split(D.key, D.hw, &sp);
    models_set_stage_split(&sp);
    models_set_ortho(D.half);
    mesh_target_begin(D.col, 0.0F, 0.0F, 0.0F);
    const bool drew = models_draw_scene_world(m, s, &D.cur->world, NULL, 1.0F, &cam, (f32)NF_W / (f32)NF_H, NF_W, NF_H, 0);
    mesh_target_end(D.col);
    models_set_ortho(0.0F);
    models_set_stage_split(NULL);
    if (!drew) return;
    D.drew = true;
    const f32 fin = (f32)x / (f32)NF_FADE, fout = (f32)(len - x) / (f32)NF_FADE;
    D.fade = SDL_clamp(SDL_min(fin, fout), 0.0F, 1.0F);
    if (D.logged_win != wi || D.logged_match != s->st.match_count) {
        D.logged_win = wi, D.logged_match = s->st.match_count;
        SDL_Log("nightflat: window %d/%d (World ticks %u..%u) on %s, straight on: the frame's middle (%.1f, %.1f), half height %.1f (the stage %.0f wide)",
                (int)wi + 1, (int)D.nw, (unsigned)D.w[wi].start, (unsigned)D.w[wi].end, D.key, (double)D.ctr[0], (double)D.ctr[1], (double)D.half,
                (double)(2.0F * D.hw));
    }
}

#ifdef SM_GPU
static const char *const kBlitGLSL =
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
    "uniform vec4 u_fade;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() { o = vec4(texture(u_col, v_uv).rgb * u_fade.x, 1.0); }\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kBlitGLSL, false, NULL, "night flat")) {
        SDL_Log("nightflat: the blit didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightflat_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!D.drew || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 fade[4] = { D.fade, 0, 0, 0 };
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16), cg_set(&u, &G.prog, "u_fade", fade, 16);
    CgTex t[1] = { { "u_col", (SDL_GPUTexture *)mesh_target_native(D.col), true, false } };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false), &u, t, 1, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void nightflat_restart(void) { D.picked = false; }

void nightflat_shutdown(void)
{
    mesh_target_destroy(D.col);
    free(D.cur);
    memset(&D, 0, sizeof D);
    D.cur_win = -1, D.logged_win = -1;
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
