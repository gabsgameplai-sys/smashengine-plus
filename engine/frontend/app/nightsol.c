// nightsol.c — the night victory screen's solitaire variation (NV_SOLITAIRE; nightex.h): Windows Solitaire's win cascade. The busiest stretch of
// the match is replayed from its log (nightrec.h) from a stationary camera framing the stage's area, no stage drawn, only the fighters
// (models_draw_scene_world layer 2), into a colour target that is NEVER CLEARED between frames (mesh_target_begin_load: only the depth is
// cleared, so the newest fighters draw whole over the old ones): every frame's fighters stay, and trail. The command composites that target.
// Settings: nightsol.h. Presentation only: nothing here reaches a session.
#include "nightex.h"
#include "nightsol.h"
#include "nightrec.h"
#include "nightvar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "rm_png.h"
#include "sm_assets.h"
#include "cssgpu.h"

#define SOL_W 960u    // the accumulation target (4:3, as every night screen)
#define SOL_H 720u

static NsolConfig s_cfg = { 3, NSOL_BG_FELT, 2.0F, 720, false, 1.0F };

NsolConfig *nightsol_config(void) { return &s_cfg; }

bool nightsol_key(const char *k, const char *v)
{
    const int i = atoi(v);
    const f32 f = (f32)atof(v);
    if (!strcmp(k, "sol_every")) s_cfg.every = i < 1 ? 1 : i > 30 ? 30 : i;
    else if (!strcmp(k, "sol_bg")) s_cfg.bg = i < 0 ? 0 : i > NSOL_BGS - 1 ? NSOL_BGS - 1 : i;
    else if (!strcmp(k, "sol_speed")) s_cfg.speed = f < 0.25F ? 0.25F : f > 8.0F ? 8.0F : f;
    else if (!strcmp(k, "sol_window")) s_cfg.window = i < 60 ? 60 : i > 3600 ? 3600 : i;
    else if (!strcmp(k, "sol_stage")) s_cfg.stage = i != 0 || !strcmp(v, "true");
    else if (!strcmp(k, "sol_zoom")) s_cfg.zoom = f < 0.3F ? 0.3F : f > 3.0F ? 3.0F : f;
    else return false;
    return true;
}

static struct {
    MeshTarget *tgt;
    Sim *sim;
    bool valid, drew, ended;
    u32 match, seed, last_timer;
    u32 t0, t1, tick;   // the replayed window [t0, t1), the sim's World tick
    f32 box[4];         // the framed area (stage units): middle x, y, half width, half height
    f32 acc;            // fractional ticks owed
    u32 frame;
    NsolConfig cfg;     // the settings the target was built with
} D;

// The busiest stretch: the window of `want` ticks with the most percent gained (any fighter's), else the match's last `want` ticks.
static void pick_window(u32 want)
{
    const u32 a = nightrec_t0(), n = nightrec_len();
    if (n <= want) {
        D.t0 = a, D.t1 = a + n;
        return;
    }
    f32 *cum = malloc((size_t)(n + 1) * sizeof *cum);
    if (!cum) {
        D.t1 = a + n, D.t0 = D.t1 - want;
        return;
    }
    cum[0] = 0.0F;
    for (u32 i = 1; i <= n; i++) {
        const f32 *p = nightrec_pct(a + i - 1), *q = i > 1 ? nightrec_pct(a + i - 2) : NULL;
        f32 d = 0.0F;
        if (p && q)
            for (s32 k = 0; k < SESSION_MAX_PLAYERS; k++) d += fabsf(p[k] - q[k]);
        cum[i] = cum[i - 1] + d + 0.001F;   // (a tiny floor: a match of no hits takes its end)
    }
    u32 best = n - want;
    f32 bs = -1.0F;
    for (u32 i = 0; i + want <= n; i++) {
        const f32 sc = cum[i + want] - cum[i];
        if (sc >= bs) bs = sc, best = i;
    }
    free(cum);
    D.t0 = a + best, D.t1 = a + best + want;
}

// A body's centre in the stage's units (nightscene.c body_centre); false: no body, or past the blast lines (KO'd).
static bool body_centre(const World *w, s32 port, f32 out[2])
{
    const Entity *e = player_active_c(w, port);
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !as->stage_game) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    const f32 k = sm_game_scale(as, e->game, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    out[0] = e->posture.pos.x * k, out[1] = (e->posture.pos.y + 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom)) * k;
    const StageRect *b = &as->stage.blast;
    return b->right > b->left ? out[0] > b->left && out[0] < b->right && out[1] > b->bottom && out[1] < b->top : true;
}

// The picture's frame: every place a fighter stands in the window (a scratch Sim steps through it once)
// and, with the stage setting, the stage's collision extent; padded.
static void frame_window(const MatchAssets *as)
{
    f32 x0 = 1e9F, x1 = -1e9F, y0 = 1e9F, y1 = -1e9F;
    const StageRect *b = &as->stage.bounds;
    if (s_cfg.stage && b->right > b->left) x0 = b->left, x1 = b->right, y0 = b->bottom < b->top ? b->bottom : b->top, y1 = b->top > b->bottom ? b->top : b->bottom;
    Sim *sc = calloc(1, sizeof(Sim));
    if (sc && nightrec_sim_at(sc, D.t0)) {
        for (u32 t = D.t0; t < D.t1; t++) {
            for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
                f32 c[2];
                if (!body_centre(&sc->world, p, c)) continue;
                if (c[0] < x0) x0 = c[0];
                if (c[0] > x1) x1 = c[0];
                if (c[1] < y0) y0 = c[1];
                if (c[1] > y1) y1 = c[1];
            }
            if (!nightrec_step(sc)) break;
        }
    }
    free(sc);
    if (x1 < x0) x0 = -100.0F, x1 = 100.0F, y0 = -20.0F, y1 = 80.0F;
    if (x1 - x0 < 60.0F) x0 -= 0.5F * (60.0F - (x1 - x0)), x1 = x0 + 60.0F;   // (a still window isn't a close-up)
    f32 hx = 0.5F * (x1 - x0) * 1.2F + 15.0F, hy = 0.5F * (y1 - y0) * 1.2F + 25.0F;   // (a fighter is ~20 units tall: room round its centre)
    const f32 asp = (f32)SOL_W / (f32)SOL_H;
    if (hx < hy * asp) hx = hy * asp;   // (fitted to the frame's shape)
    else hy = hx / asp;
    D.box[0] = 0.5F * (x0 + x1), D.box[1] = 0.5F * (y0 + y1), D.box[2] = hx, D.box[3] = hy;
}

static void bg_colour(f32 c[3])
{
    if (s_cfg.bg == NSOL_BG_FELT) c[0] = 0.0F, c[1] = 0.32F, c[2] = 0.13F;   // (Windows Solitaire's table, a little darker)
    else c[0] = c[1] = c[2] = 0.0F;
}

static bool active(const FSession *s)
{
    return s && s->st.phase == SESSION_RESULTS && session_night(&s->st) && nightrec_ready(s) && nightvar_pick(s) == NV_SOLITAIRE;
}

void nightsol_pre_frame(Models *m, const FSession *s)
{
    D.drew = false;
    if (!m || !active(s)) {
        D.valid = false;
        return;
    }
    const MatchAssets *as = fsession_match_assets(s);
    if (!as || !as->stage_game) return;
    if (!D.tgt) D.tgt = mesh_target_create_float(SOL_W, SOL_H);
    if (!D.tgt) return;
    if (!D.sim) D.sim = calloc(1, sizeof(Sim));
    if (!D.sim) return;
    // (re)start: a new match, the results' clock back at its start, or a setting that changes the picture
    if (!D.valid || D.match != s->st.match_count || D.seed != s->st.seed || s->st.timer < D.last_timer || D.cfg.bg != s_cfg.bg ||
        D.cfg.window != s_cfg.window || D.cfg.zoom != s_cfg.zoom || D.cfg.stage != s_cfg.stage) {
        pick_window((u32)s_cfg.window);
        if (!nightrec_sim_at(D.sim, D.t0)) return;
        frame_window(as);
        D.tick = D.t0, D.acc = 0.0F, D.frame = 0, D.ended = false, D.valid = true;
        D.match = s->st.match_count, D.seed = s->st.seed;
        D.cfg = s_cfg;
        f32 c[3];
        bg_colour(c);
        mesh_target_clear(D.tgt, c[0], c[1], c[2], 1.0F);
        SDL_Log("nightsol: replaying World ticks %u..%u (of the log's %u..%u), every %d, speed %g", D.t0, D.t1, nightrec_t0(), nightrec_t0() + nightrec_len(), s_cfg.every,
                (double)s_cfg.speed);
    }
    D.last_timer = s->st.timer;
    D.drew = true;   // (the target holds the trail even on frames it isn't drawn into)
    if (D.ended) return;
    // step: speed ticks a frame
    D.acc += s_cfg.speed;
    bool moved = D.frame == 0;
    while (D.acc >= 1.0F) {
        D.acc -= 1.0F;
        if (D.tick + 1u >= D.t1 || !nightrec_step(D.sim)) {
            D.ended = true;
            break;
        }
        D.tick++;
        moved = true;
    }
    const bool draw = moved && D.frame % (u32)s_cfg.every == 0;
    D.frame++;
    if (!draw) return;
    // the stationary camera: square on to the framed area (zoom: 1 holds it exactly)
    const f32 aspect = (f32)SOL_W / (f32)SOL_H, fovy = 40.0F;
    const f32 th = tanf(fovy * 0.5F * 0.017453292519943295F);
    const f32 dist = D.box[3] / th / s_cfg.zoom;
    CameraPersp cam = { 0 };
    cam.at = (Vec3){ D.box[0], D.box[1], 0.0F };
    cam.eye = (Vec3){ D.box[0], D.box[1], dist };
    cam.fovy_deg = fovy;
    mesh_target_begin_load(D.tgt);
    mesh_set_suppress(true);   // (the stage and its background out: models_draw_scene_world lifts it for the fighters; layer 2 alone only hides what it draws as the stage)
    models_draw_scene_world(m, s, &D.sim->world, NULL, 1.0F, &cam, aspect, SOL_W, SOL_H, 2);
    mesh_set_suppress(false);
    mesh_target_end(D.tgt);
    if (getenv("SM_SOL_DUMP") && s->st.timer >= (u32)atoi(getenv("SM_SOL_DUMP")) && s->st.timer < (u32)atoi(getenv("SM_SOL_DUMP")) + 3) {   // dev: the target as a PNG at that results tick
        f32 *px = malloc((size_t)SOL_W * SOL_H * 16);
        u8 *png = malloc((size_t)SOL_W * SOL_H * 4);
        if (px && png && mesh_target_read(D.tgt, px)) {
            for (u32 y = 0; y < SOL_H; y++)
                for (u32 x = 0; x < SOL_W; x++)
                    for (int k = 0; k < 4; k++) {
                        const f32 v = px[((size_t)(SOL_H - 1 - y) * SOL_W + x) * 4 + (size_t)k];
                        png[((size_t)y * SOL_W + x) * 4 + (size_t)k] = k == 3 ? 255 : (u8)(v < 0 ? 0 : v > 1 ? 255 : v * 255.0F);
                    }
            char fn[600];
            snprintf(fn, sizeof fn, "%s/sol_%u.png", getenv("SM_SOL_DUMP_DIR") ? getenv("SM_SOL_DUMP_DIR") : ".", (unsigned)s->st.timer);
            rm_write_png(fn, png, SOL_W, SOL_H);
            SDL_Log("nightsol: dumped %s", fn);
        }
        free(px), free(png);
    }
}

bool nightsol_showing(void) { return D.drew; }

#ifdef SM_GPU
// A plain blit of the accumulation target into the command's rectangle.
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
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  o = vec4(texture(u_col, v_uv).rgb, 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kBlitGLSL, false, NULL, "night solitaire")) {
        SDL_Log("nightsol: the blit didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightsol_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!D.drew || !D.tgt || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };   // top left, top right, bottom right, bottom left
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16);
    CgTex t[1] = { { "u_col", (SDL_GPUTexture *)mesh_target_native(D.tgt), true, false } };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false), &u, t, 1, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void nightsol_shutdown(void)
{
    mesh_target_destroy(D.tgt);
    free(D.sim);
    memset(&D, 0, sizeof D);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
