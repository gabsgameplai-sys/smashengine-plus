// nightant.c — the night victory screen's ant's view variation (NV_ANT; nightex.h; research/ui/night_variations.md item 4): a camera on the
// main floor at the front of the stage looking up at the fighters, stationary per window, in slow motion. The windows come from a scan of the
// match log: stepped once into the fighters' body centres (a few ms a frame at the start of the results, black until done), every candidate
// window scored by how long both fighters are in the camera's view and near it (and near the floor, and by landed hits), the best (up to
// three, apart) played in a loop with a fade between. Presentation only.
#include "nightbeat.h"
#include "nightant.h"
#include "nightex.h"
#include "nightrec.h"
#include "nightvar.h"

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

#define NA_W 960u
#define NA_H 720u
#define NA_FADE 20u       // results ticks: a window fades in from black and out to it
#define NA_WIN 150u       // a window's length in World ticks (2.5 s of play)
#define NA_STEP 15u       // candidate windows start this many ticks apart
#define NA_MAX 3
#define NA_PORTS SESSION_MAX_PLAYERS

static NaConfig s_cfg = { 0.35F, 78.0F, 1.2F, 0.0F };
static bool s_cfg_init;

NaConfig *nightant_config(void) { return &s_cfg; }
void nightant_defaults(NaConfig *c) { c->slowmo = 0.35F, c->fovy = 78.0F, c->height = 1.2F, c->tilt = 0.0F; }


typedef struct Win {
    u32 start;               // World tick
    f32 score, vis, prox, hit;
    f32 ax, ay;              // the camera's aim at (stage units)
    f32 dist;                // its distance in front (z)
} Win;

static struct {
    // the scan
    Sim *scan;
    u32 scan_at, scan_n;     // ticks stepped / to step
    f32 (*pos)[NA_PORTS][3]; // each logged tick's body centres
    u8 *have;                // bit p: port p's body was there
    u8 *hit;                 // a percent rose at this tick
    bool scanned;
    u32 match, seed;
    const MatchAssets *as;
    // the result
    Win w[NA_MAX];
    s32 nw;
    f32 floor_y, width;
    // playback
    Sim *cur, *prv;
    u32 cur_at;
    s32 prv_at;
    bool drew;
    MeshTarget *col;
    f32 fade;
} A;

// The eye for a window aimed at (ax, ay, 0) with its distance `dist` (the stage's units): the floor camera `dist` in front at the set height, or (tilt
// > 0) `dist` along a line of sight `tilt` degrees off straight up, leaning to the front, but never under the main floor plus the height (from
// under it the stage's underside fills the view): nearer then, so a window with the fighters high up scores better.
static void ant_eye(f32 ax, f32 ay, f32 dist, f32 eye[3])
{
    if (s_cfg.tilt > 0.0F) {
        const f32 th = s_cfg.tilt * 0.017453292519943295F, low = A.floor_y + s_cfg.height * 0.01F * A.width;
        if (ay - dist * cosf(th) < low) dist = fmaxf(ay - low, 1.0F) / cosf(th);   // (never under the main floor: its underside would fill the view)
        eye[0] = ax, eye[1] = ay - dist * cosf(th), eye[2] = dist * sinf(th);
    } else eye[0] = ax, eye[1] = A.floor_y + s_cfg.height * 0.01F * A.width, eye[2] = dist;
}

// A body's centre (as nightscene.c's body_centre: its collision diamond's middle, in the stage's units); false: none, or past the blast lines.
static bool body_centre(const World *w, s32 port, f32 out[3])
{
    const Entity *e = player_active_c(w, port);
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !as->stage_game) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    const f32 k = sm_game_scale(as, e->game, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    out[0] = e->posture.pos.x * k, out[1] = (e->posture.pos.y + 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom)) * k, out[2] = e->posture.pos.z * k;
    const StageRect *b = &as->stage.blast;
    return b->right > b->left ? out[0] > b->left && out[0] < b->right && out[1] > b->bottom && out[1] < b->top : true;
}

static void scan_free(void)
{
    free(A.scan), free(A.pos), free(A.have), free(A.hit);
    A.scan = NULL, A.pos = NULL, A.have = A.hit = NULL;
}

// The main floor: the longest floor line of the stage's collision geometry (its height, mean over the polyline).
static void find_floor(const MatchAssets *as)
{
    const Stage *st = &as->stage;
    f32 best = -1.0F, y = 0.0F;
    for (s32 i = 0; i < st->nlines; i++) {
        const StageLine *ln = &st->lines[i];
        if (ln->kind != SM_LINE_FLOOR || ln->nverts < 2) continue;
        const Vec2 off = ln->object >= 0 && ln->object < st->nobjects ? st->objects[ln->object].offset : (Vec2){ 0, 0 };
        f32 x0 = 1e30F, x1 = -1e30F, sy = 0.0F;
        for (s32 k = 0; k < ln->nverts; k++) {
            const Vec2 p = st->verts[ln->v0 + k].pos;
            if (p.x + off.x < x0) x0 = p.x + off.x;
            if (p.x + off.x > x1) x1 = p.x + off.x;
            sy += p.y + off.y;
        }
        if (x1 - x0 > best) best = x1 - x0, y = sy / (f32)ln->nverts;
    }
    A.floor_y = best > 0.0F ? y : st->bounds.bottom;
    A.width = st->bounds.right > st->bounds.left ? st->bounds.right - st->bounds.left : 200.0F;
}

typedef struct Cam { f32 eye[3], fwd[3], right[3], up[3], th, asp; } Cam;

static void cam_make(Cam *c, const f32 eye[3], const f32 at[3], f32 fovy, f32 aspect)
{
    f32 f[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
    const f32 l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) f[i] /= l > 1e-6F ? l : 1.0F;
    f32 r[3] = { f[2], 0.0F, -f[0] };   // forward x world up (0,1,0)
    const f32 rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    for (int i = 0; i < 3; i++) r[i] /= rl > 1e-6F ? rl : 1.0F;
    memcpy(c->eye, eye, sizeof c->eye), memcpy(c->fwd, f, sizeof c->fwd), memcpy(c->right, r, sizeof c->right);
    c->up[0] = r[1] * f[2] - r[2] * f[1], c->up[1] = r[2] * f[0] - r[0] * f[2], c->up[2] = r[0] * f[1] - r[1] * f[0];
    c->th = tanf(fovy * 0.5F * 0.017453292519943295F), c->asp = aspect;
}

// p's normalised screen position (-1..1) in camera c; false: behind it.
static bool cam_project(const Cam *c, const f32 p[3], f32 *sx, f32 *sy, f32 *dist)
{
    const f32 d[3] = { p[0] - c->eye[0], p[1] - c->eye[1], p[2] - c->eye[2] };
    const f32 z = d[0] * c->fwd[0] + d[1] * c->fwd[1] + d[2] * c->fwd[2];
    if (z < 1.0F) return false;
    *sx = (d[0] * c->right[0] + d[1] * c->right[1] + d[2] * c->right[2]) / (z * c->th * c->asp);
    *sy = (d[0] * c->up[0] + d[1] * c->up[1] + d[2] * c->up[2]) / (z * c->th);
    *dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return true;
}

// The aim and the eye for a window at distance dist (a fraction of the stage's width) from the logged centres in [t, t + NA_WIN).
static bool window_cam(u32 t, f32 dist_frac, Cam *cam, Win *w)
{
    f32 sx = 0, sy = 0;
    s32 n = 0;
    for (u32 i = t; i < t + NA_WIN && i < A.scan_n; i++) {
        f32 xs = 0, ys = 0;
        s32 k = 0;
        for (s32 p = 0; p < NA_PORTS; p++)
            if (A.have[i] & (1 << p)) xs += A.pos[i][p][0], ys += A.pos[i][p][1], k++;
        if (k) sx += xs / (f32)k, sy += ys / (f32)k, n++;
    }
    if (n < (s32)NA_WIN / 3) return false;
    w->ax = sx / (f32)n, w->ay = sy / (f32)n, w->dist = dist_frac * A.width;
    f32 eye[3];
    ant_eye(w->ax, w->ay, w->dist, eye);
    const f32 at[3] = { w->ax, w->ay, 0.0F };
    cam_make(cam, eye, at, s_cfg.fovy, (f32)NA_W / (f32)NA_H);
    return true;
}

// The window at t scored at one distance: the fraction of its ticks both fighters (every port on the field, at least two) are in view,
// how near the camera and the floor they are, and whether a hit lands in it.
static void score_window(u32 t, f32 dist_frac, Win *out)
{
    Cam cam;
    memset(out, 0, sizeof *out);
    out->start = t;
    if (!window_cam(t, dist_frac, &cam, out)) return;
    s32 good = 0;
    f32 dsum = 0, hsum = 0;
    bool hit = false;
    for (u32 i = t; i < t + NA_WIN && i < A.scan_n; i++) {
        hit |= A.hit[i] != 0;
        s32 k = 0, in = 0;
        f32 d = 0, h = 0;
        for (s32 p = 0; p < NA_PORTS; p++) {
            if (!(A.have[i] & (1 << p))) continue;
            k++;
            f32 x, y, dd;
            if (cam_project(&cam, A.pos[i][p], &x, &y, &dd) && fabsf(x) < 0.85F && fabsf(y) < 0.82F) in++, d += dd, h += A.pos[i][p][1] - A.floor_y;
        }
        if (k >= 2 && in == k) good++, dsum += d / (f32)k, hsum += h / (f32)k;
    }
    out->vis = (f32)good / (f32)NA_WIN;
    if (good) {
        const f32 dm = dsum / (f32)good, hm = hsum / (f32)good;
        out->prox = 1.0F / (1.0F + dm / (0.6F * A.width));
        const f32 fl = 1.0F / (1.0F + (hm > 0.0F ? hm : 0.0F) / (0.25F * A.width));
        out->prox = 0.5F * (out->prox + fl);
    }
    out->hit = hit ? 1.0F : 0.0F;
    out->score = out->vis * (0.45F + 0.55F * out->prox) + 0.2F * out->hit * out->vis;
}

static void choose_windows(void)
{
    static const f32 kDist[] = { 0.09F, 0.13F, 0.18F, 0.26F, 0.36F, 0.5F, 0.7F };   // the camera's distance in front, a fraction of the stage's width
    Win *cand = NULL;
    s32 nc = 0, cap = 0;
    for (u32 t = 0; t + NA_WIN <= A.scan_n; t += NA_STEP) {
        Win best = { 0 };
        for (u32 d = 0; d < sizeof kDist / sizeof *kDist; d++) {
            Win w;
            score_window(t, kDist[d], &w);
            if (w.score > best.score) best = w;
        }
        if (best.score <= 0.0F) continue;
        if (nc == cap) {
            cap = cap ? cap * 2 : 64;
            Win *n = realloc(cand, (size_t)cap * sizeof *cand);
            if (!n) break;
            cand = n;
        }
        cand[nc++] = best;
    }
    A.nw = 0;
    for (s32 pick = 0; pick < NA_MAX && nc; pick++) {
        s32 bi = -1;
        for (s32 i = 0; i < nc; i++) {
            bool apart = true;
            for (s32 j = 0; j < A.nw; j++) apart &= cand[i].start + NA_WIN <= A.w[j].start || A.w[j].start + NA_WIN <= cand[i].start;
            if (apart && (bi < 0 || cand[i].score > cand[bi].score)) bi = i;
        }
        if (bi < 0 || (A.nw && cand[bi].score < 0.5F * A.w[0].score)) break;
        A.w[A.nw++] = cand[bi];
    }
    free(cand);
    // played in match order
    for (s32 i = 1; i < A.nw; i++)
        for (s32 j = i; j > 0 && A.w[j].start < A.w[j - 1].start; j--) {
            const Win tmp = A.w[j];
            A.w[j] = A.w[j - 1], A.w[j - 1] = tmp;
        }
    for (s32 i = 0; i < A.nw; i++)
        SDL_Log("nightant: window %d: ticks %u..%u (log tick %u), score %.3f (both in view %.2f, nearness %.2f, hit %d), aim (%.1f, %.1f), %.1f in front, floor %.1f, stage %.0f wide",
                (int)i + 1, (unsigned)(nightrec_t0() + A.w[i].start), (unsigned)(nightrec_t0() + A.w[i].start + NA_WIN), (unsigned)A.w[i].start, (double)A.w[i].score,
                (double)A.w[i].vis, (double)A.w[i].prox, (int)A.w[i].hit, (double)A.w[i].ax, (double)A.w[i].ay, (double)A.w[i].dist, (double)A.floor_y, (double)A.width);
    if (!A.nw) SDL_Log("nightant: no window to show");
}

static bool active(const FSession *s)
{
    return s && s->st.phase == SESSION_RESULTS && session_night(&s->st) && nightrec_ready(s) && nightvar_pick(s) == NV_ANT;
}

static void reset(const FSession *s)
{
    scan_free();
    memset(&A.w, 0, sizeof A.w);
    A.nw = 0, A.scanned = false, A.scan_at = A.scan_n = 0;
    A.match = s->st.match_count, A.seed = s->st.seed, A.as = fsession_match_assets(s);
    A.cur_at = 0, A.prv_at = -1;
}

// One slice of the scan: the log stepped for about 4 ms.
static void scan_some(void)
{
    const u64 t0 = SDL_GetTicksNS();
    if (!A.scan) {
        A.scan_n = nightrec_len();
        A.scan = calloc(1, sizeof(Sim));
        A.pos = calloc(A.scan_n ? A.scan_n : 1, sizeof *A.pos);
        A.have = calloc(A.scan_n ? A.scan_n : 1, 1);
        A.hit = calloc(A.scan_n ? A.scan_n : 1, 1);
        if (!A.scan || !A.pos || !A.have || !A.hit || !nightrec_sim_at(A.scan, nightrec_t0())) {
            scan_free();
            A.scanned = true;
            return;
        }
        find_floor(A.as);
        A.scan_at = 0;
    }
    while (A.scan_at < A.scan_n && (A.scan_at % 16 != 0 || (SDL_GetTicksNS() - t0) < 4000000ull)) {
        const u32 i = A.scan_at;
        for (s32 p = 0; p < NA_PORTS; p++)
            if (body_centre(&A.scan->world, p, A.pos[i][p])) A.have[i] |= (u8)(1 << p);
        if (i) {
            const f32 *a = nightrec_pct(nightrec_t0() + i - 1), *b = nightrec_pct(nightrec_t0() + i);
            for (s32 p = 0; a && b && p < NA_PORTS; p++)
                if (b[p] > a[p] + 0.01F) A.hit[i] = 1;
        }
        A.scan_at++;
        if (!nightrec_step(A.scan)) {
            A.scan_n = A.scan_at;
            break;
        }
    }
    if (A.scan_at >= A.scan_n) {
        const u64 t1 = SDL_GetTicksNS();
        choose_windows();
        SDL_Log("nightant: scanned %u ticks, chose %d window(s) (%.1f ms to score)", (unsigned)A.scan_n, (int)A.nw, (double)(SDL_GetTicksNS() - t1) * 1e-6);
        scan_free();
        A.scanned = true;
    }
}

// cur at World tick want + 1 (prv at want) of the log; false: the log doesn't cover it.
static bool seek(u32 want)
{
    if (!A.cur) A.cur = calloc(1, sizeof(Sim)), A.prv = calloc(1, sizeof(Sim));
    if (!A.cur || !A.prv) return false;
    const u32 tick = nightrec_t0() + want;
    if (A.cur_at == 0 || A.cur_at > tick + 1u || A.cur_at + 400u < tick) {
        if (!nightrec_sim_at(A.cur, tick)) return false;
        A.cur_at = tick, A.prv_at = -1;
    }
    while (A.cur_at < tick + 1u) {
        if (A.cur_at == tick) memcpy(A.prv, A.cur, sizeof(Sim)), A.prv_at = (s32)tick;
        if (!nightrec_step(A.cur)) return false;
        A.cur_at++;
    }
    return true;
}

void nightant_pre_frame(Models *m, const FSession *s)
{
    A.drew = false;
    if (!s_cfg_init) s_cfg_init = true;
    if (!m || !active(s)) return;
    if (!A.as || A.match != s->st.match_count || A.seed != s->st.seed || A.as != fsession_match_assets(s)) reset(s);
    if (!A.as || !A.as->stage_game) return;
    if (!A.scanned) scan_some();
    if (!A.col) A.col = mesh_target_create_float(NA_W, NA_H);
    if (!A.col) return;
    A.drew = true;   // (black until the scan is done)
    A.fade = 0.0F;
    if (!A.scanned || !A.nw) return;
    const f32 sm = s_cfg.slowmo > 0.05F ? s_cfg.slowmo : 0.05F;
    const f32 len = (f32)NA_WIN / sm;
    const f32 wdur[NA_MAX] = { len, len, len };
    const f32 x = fmodf(nightbeat_warp(NB_KEY_WINDOWS, (f32)s->st.timer, wdur, A.nw), len * (f32)A.nw);   // (the windows' cuts on the jingle's cue beats: nightbeat.h)
    const s32 wi = (s32)(x / len) < A.nw ? (s32)(x / len) : A.nw - 1;
    const f32 u = x - (f32)wi * len;
    f32 T = (f32)A.w[wi].start + u * sm;
    if (T > (f32)(A.w[wi].start + NA_WIN) - 0.001F) T = (f32)(A.w[wi].start + NA_WIN) - 0.001F;
    const u32 base = (u32)floorf(T);
    const f32 alpha = T - (f32)base;
    if (!seek(base)) return;
    const World *prev = A.prv_at == (s32)(nightrec_t0() + base) ? &A.prv->world : NULL;
    const Win *w = &A.w[wi];
    const MatchAssets *as = A.as;
    (void)as;
    const f32 fin = u / (f32)NA_FADE, fout = (len - u) / (f32)NA_FADE;
    A.fade = fin < fout ? fin : fout;
    A.fade = A.fade > 1.0F ? 1.0F : A.fade < 0.0F ? 0.0F : A.fade;
    CameraPersp cam = { 0 };
    f32 eye[3];
    ant_eye(w->ax, w->ay, w->dist, eye);
    cam.eye = (Vec3){ eye[0], eye[1], eye[2] };
    cam.at = (Vec3){ w->ax, w->ay, 0.0F };
    cam.fovy_deg = s_cfg.fovy;
    if (s_cfg.tilt > 0.0F) cam.up = (Vec3){ 0.0F, 0.0F, 1.0F };   // (the screen's up: the stage's front, so its right stays the stage's right)
    mesh_target_begin(A.col, 0.0F, 0.0F, 0.0F);
    const bool ok = models_draw_scene_world(m, s, &A.cur->world, prev, alpha, &cam, (f32)NA_W / (f32)NA_H, NA_W, NA_H, 0);
    mesh_target_end(A.col);
    if (!ok) A.fade = 0.0F;
    static s32 logged = -1;
    if (logged != wi) {
        logged = wi;
        SDL_Log("nightant: showing window %d/%d at results tick %u (log tick %u, slowmo %.2f)", (int)wi + 1, (int)A.nw, (unsigned)s->st.timer, (unsigned)base, (double)sm);
    }
}

bool nightant_showing(void) { return A.drew; }

#ifdef SM_GPU
// A plain blit of the target, times the fade (the targets hold GL's orientation: v = 1 the top).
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
    "uniform vec4 u_eye;\n"   // w: the fade
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec3 c = texture(u_col, v_uv).rgb * u_eye.w;\n"
    "  if (!(c.r == c.r) || !(c.g == c.g) || !(c.b == c.b)) c = vec3(0.0);\n"
    "  o = vec4(clamp(c, 0.0, 1.0), 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kBlitGLSL, false, NULL, "night ant")) {
        SDL_Log("nightant: the blit didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightant_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!A.drew || !A.col || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 eye[4] = { 0, 0, 0, A.fade };
    cg_set(&u, &G.prog, "u_a", qa, 16), cg_set(&u, &G.prog, "u_b", qb, 16), cg_set(&u, &G.prog, "u_eye", eye, 16);
    CgTex t[1] = { { "u_col", (SDL_GPUTexture *)mesh_target_native(A.col), true, false } };
    cg_draw(&G.prog, cg_pipeline(&G.prog, CG_OPAQUE, cf, df, false), &u, t, 1, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void nightant_shutdown(void)
{
    scan_free();
    mesh_target_destroy(A.col);
    free(A.cur), free(A.prv);
    memset(&A, 0, sizeof A);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}
