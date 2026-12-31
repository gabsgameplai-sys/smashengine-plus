// nightvoid.c — see nightvoid.h. The void variation: the match's windows (the scenes' picks, nightscene_window, else the match's last seconds)
// replayed at normal speed from the match log (nightrec.h) on the stage with its background parts filtered out (models.h "The stage split"),
// from a stationary camera at the stage's middle, in front, turned to an edge; into a target, blitted over black by the night picture command.
#include "nightbeat.h"
#include "nightvoid.h"
#include "nightex.h"
#include "nightrec.h"
#include "nightscene.h"
#include "nightvar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_path.h"
#include "sm_player.h"
#include "ui/results_pool.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define NV_W 960u
#define NV_H 720u
#define NV_FADE 8u          // results ticks: the shot fades in from black and out to it
#define NV_MAX_WIN 2
#define NV_MIN_LEN 90u      // World ticks: a window shorter than this is lengthened
#define NV_IDS 256          // forced parts a stage's table entry holds, each list
#define NV_STAGES 64        // stages in the table

static NvVoidConfig s_cfg;
static bool s_cfg_init;

void nightvoid_defaults(NvVoidConfig *c)
{
    memset(c, 0, sizeof *c);
    c->edge = 0, c->yaw = 72.0F, c->tilt = 4.0F, c->front = 0.55F, c->height = 10.0F, c->fovy = 62.0F, c->show = NV_VOID_VOID, c->solo = 0;
}

NvVoidConfig *nightvoid_config(void)
{
    if (!s_cfg_init) s_cfg_init = true, nightvoid_defaults(&s_cfg);
    return &s_cfg;
}

// --- the override table ---------------------------------------------------------------------------------------------------

typedef struct TabEntry {
    char key[64];
    u32 stage[NV_IDS], bg[NV_IDS];
    u32 nstage, nbg;
} TabEntry;
static TabEntry s_tab[NV_STAGES];
static s32 s_ntab;
static bool s_tab_loaded;

static const char *tab_path(void)
{
    static char b[1100];
    char d[1024];
    snprintf(b, sizeof b, "%s/void_stages.toml", sm_night_path("victory/night", d, sizeof d));   // (the night pack's: sm_path.h)
    return b;
}

static void ids_parse(const char *p, u32 *out, u32 *n)
{
    *n = 0;
    while (*p && *p != '\n') {
        while (*p == ' ' || *p == ',' || *p == '[') p++;
        char *e;
        const unsigned long v = strtoul(p, &e, 10);
        if (e == p) break;
        if (*n < NV_IDS) out[(*n)++] = (u32)v;
        p = e;
    }
}

static void tab_load(void)
{
    s_tab_loaded = true;
    size_t n = 0;
    char *t = (char *)SDL_LoadFile(tab_path(), &n);
    if (!t) return;
    TabEntry *cur = NULL;
    for (char *l = t; l && *l;) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        while (*l == ' ' || *l == '\t') l++;
        if (*l == '[') {
            cur = NULL;
            char *r = strchr(l, ']');
            if (r && s_ntab < NV_STAGES) {
                cur = &s_tab[s_ntab++];
                memset(cur, 0, sizeof *cur);
                snprintf(cur->key, sizeof cur->key, "%.*s", (int)(r - l - 1), l + 1);
            }
        } else if (cur && !strncmp(l, "stage", 5) && strchr(l, '=')) {
            ids_parse(strchr(l, '=') + 1, cur->stage, &cur->nstage);
        } else if (cur && !strncmp(l, "bg", 2) && strchr(l, '=')) {
            ids_parse(strchr(l, '=') + 1, cur->bg, &cur->nbg);
        }
        l = e ? e + 1 : NULL;
    }
    SDL_free(t);
}

static TabEntry *tab_find(const char *key, bool make)
{
    if (!s_tab_loaded) tab_load();
    for (s32 i = 0; i < s_ntab; i++)
        if (!strcmp(s_tab[i].key, key)) return &s_tab[i];
    if (!make || s_ntab >= NV_STAGES) return NULL;
    TabEntry *t = &s_tab[s_ntab++];
    memset(t, 0, sizeof *t);
    snprintf(t->key, sizeof t->key, "%s", key);
    return t;
}

void nightvoid_save(void)
{
    if (!s_tab_loaded) tab_load();
    FILE *f = fopen(tab_path(), "w");
    if (!f) {
        SDL_Log("nightvoid: can't write %s", tab_path());
        return;
    }
    fprintf(f, "# the void variation's stage split (nightvoid.c): per stage, the parts forced to the stage (`stage`) or to the background (`bg`) over\n"
               "# the game's own classes. Part ids are the studio's picker's (set << 20 | part index). Written by the victory studio's picker.\n");
    for (s32 i = 0; i < s_ntab; i++) {
        const TabEntry *t = &s_tab[i];
        if (!t->nstage && !t->nbg) continue;
        fprintf(f, "\n[%s]\n", t->key);
        if (t->nstage) {
            fprintf(f, "stage = ");
            for (u32 k = 0; k < t->nstage; k++) fprintf(f, "%s%u", k ? ", " : "", (unsigned)t->stage[k]);
            fprintf(f, "\n");
        }
        if (t->nbg) {
            fprintf(f, "bg = ");
            for (u32 k = 0; k < t->nbg; k++) fprintf(f, "%s%u", k ? ", " : "", (unsigned)t->bg[k]);
            fprintf(f, "\n");
        }
    }
    fclose(f);
}

// --- the shot ----------------------------------------------------------------------------------------------------------------

typedef struct Win {
    u32 start, end;      // World ticks
    bool ready;          // the camera below is measured
    f32 eye[3], at[3];
    s32 sign;            // the edge: +1 right, -1 left
} Win;

static struct {
    Win w[NV_MAX_WIN];
    s32 nw;
    u32 match, seed;     // the pick of windows is for this match
    bool picked;
    Sim *cur;
    s32 cur_win;         // the window cur is on (-1 none)
    u32 at;              // cur's World tick
    MeshTarget *col;
    bool drew;
    f32 fade;
    char key[64];        // the stage's key
    f32 hw;              // the stage's half width (the collision bounds'), stage units
    ModelsSplitPart cat[MODELS_SPLIT_CAT];
    s32 ncat;
    s32 logged_win;
    u32 logged_match;
} D = { .cur_win = -1, .logged_win = -1 };

bool nightvoid_showing(void) { return D.drew; }
const char *nightvoid_stage(void) { return D.key; }

s32 nightvoid_parts(NvVoidPart *out, s32 cap)
{
    const TabEntry *t = D.key[0] ? tab_find(D.key, false) : NULL;
    s32 n = 0;
    for (s32 i = 0; i < D.ncat && n < cap; i++) {
        NvVoidPart *p = &out[n++];
        p->id = D.cat[i].id, p->pass = D.cat[i].pass, p->bg_auto = D.cat[i].bg_auto, p->bg = D.cat[i].bg, p->forced = -1;
        for (u32 k = 0; t && k < t->nstage; k++) p->forced = t->stage[k] == p->id ? 0 : p->forced;
        for (u32 k = 0; t && k < t->nbg; k++) p->forced = t->bg[k] == p->id ? 1 : p->forced;
    }
    return n;
}

static void list_drop(u32 *l, u32 *n, u32 id)
{
    for (u32 i = 0; i < *n; i++)
        if (l[i] == id) l[i] = l[--*n], i--;
}

void nightvoid_force(u32 id, s32 want)
{
    if (!D.key[0]) return;
    TabEntry *t = tab_find(D.key, true);
    if (!t) return;
    list_drop(t->stage, &t->nstage, id), list_drop(t->bg, &t->nbg, id);
    if (want == 0 && t->nstage < NV_IDS) t->stage[t->nstage++] = id;
    if (want == 1 && t->nbg < NV_IDS) t->bg[t->nbg++] = id;
}

// The match's windows: the scenes' planned ones (the first and the last), else the match's last seconds before the decision.
static void pick_windows(const FSession *s)
{
    D.nw = 0;
    const u32 t0 = nightrec_t0(), end = t0 + nightrec_len();
    const s32 np = nightscene_planned();
    s32 idx[NV_MAX_WIN] = { np - 1, 0 };
    for (s32 k = 0; k < NV_MAX_WIN && np > 0; k++) {
        if (k == 1 && (np < 2 || idx[1] == idx[0])) break;
        NsWindow w;
        if (!nightscene_window(idx[k], &w)) continue;
        D.w[D.nw++] = (Win){ .start = w.start, .end = w.end };
    }
    if (!D.nw) {
        const u32 dec = s->st.kills.decided_tick && s->st.kills.decided_tick < end ? s->st.kills.decided_tick : end;
        D.w[D.nw++] = (Win){ .start = dec > t0 + 300u ? dec - 300u : t0, .end = dec };
    }
    for (s32 i = 0; i < D.nw; i++) {
        Win *w = &D.w[i];
        if (w->start < t0) w->start = t0;
        if (w->end > end) w->end = end;
        if (w->end < w->start + NV_MIN_LEN) w->end = w->start + NV_MIN_LEN < end ? w->start + NV_MIN_LEN : end;
    }
    D.picked = true, D.match = s->st.match_count, D.seed = s->st.seed;
    for (s32 i = 0; i < NV_MAX_WIN; i++) D.w[i].ready = false;
}

// A body's middle in the stage's units (as nightscene.c body_centre); false: none, or past the blast lines.
static bool body(const World *w, s32 port, f32 out[3])
{
    const Entity *e = port >= 0 && port < SESSION_MAX_PLAYERS ? player_active_c(w, port) : NULL;
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !as->stage_game) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    const f32 k = sm_game_scale(as, e->game, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    out[0] = e->posture.pos.x * k, out[1] = (e->posture.pos.y + 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom)) * k, out[2] = e->posture.pos.z * k;
    const StageRect *b = &as->stage.blast;
    return b->right > b->left ? out[0] > b->left && out[0] < b->right && out[1] > b->bottom && out[1] < b->top : true;
}

static int cmpf(const void *a, const void *b) { return *(const f32 *)a < *(const f32 *)b ? -1 : *(const f32 *)a > *(const f32 *)b; }

// cur at World tick `want` of window i (stepping on from where it is, or from the log again).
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

// Window i's camera: its edge (the one the fighters spent the window nearer, or the config's), and the eye at the stage's middle, in front, at
// the fighters' median height, looking round toward it.
static bool measure(const FSession *s, s32 i)
{
    Win *w = &D.w[i];
    const MatchAssets *as = nightrec_assets();
    if (!as || !as->stage_game) return false;
    if (!seek(i, w->start)) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, D.cur->world.rules.xg_size);
    const StageRect *b = &as->stage.bounds;
    const f32 hw = b->right > b->left ? 0.5F * (b->right - b->left) : 100.0F;
    const f32 cx = b->right > b->left ? 0.5F * (b->left + b->right) : 0.0F;
    f32 xs[1024], ys[1024];
    s32 n = 0;
    f32 sx = 0;
    for (u32 t = w->start; t < w->end && n < 1024; t += 3u) {
        if (!seek(i, t)) break;
        for (s32 p = 0; p < SESSION_MAX_PLAYERS && n < 1024; p++) {
            f32 c[3];
            if (!body(&D.cur->world, p, c)) continue;
            xs[n] = c[0], ys[n] = c[1], sx += c[0] - cx, n++;
        }
    }
    (void)s;
    f32 ym = 0;
    if (n) qsort(ys, (size_t)n, sizeof ys[0], cmpf), ym = ys[n / 2];
    (void)xs;
    const NvVoidConfig *c = nightvoid_config();
    D.hw = hw;
    w->sign = c->edge == 1 ? -1 : c->edge == 2 ? 1 : sx < 0.0F ? -1 : 1;
    const f32 k = kst > 0.0F ? 1.0F / kst : 1.0F;
    w->eye[0] = cx, w->eye[1] = ym + c->height * k, w->eye[2] = c->front * hw;
    w->ready = true;
    D.at = (u32)-1;   // (seek again from the window's start)
    D.cur_win = -1;
    return true;
}

static void camera_of(const Win *w, CameraPersp *cam)
{
    const NvVoidConfig *c = nightvoid_config();
    const f32 d2r = 0.017453292519943295F, yaw = c->yaw * d2r, el = c->tilt * d2r;
    const f32 dx = (f32)w->sign * sinf(yaw) * cosf(el), dy = sinf(el), dz = -cosf(yaw) * cosf(el);
    cam->eye = (Vec3){ w->eye[0], w->eye[1], w->eye[2] };
    cam->at = (Vec3){ w->eye[0] + dx * 100.0F, w->eye[1] + dy * 100.0F, w->eye[2] + dz * 100.0F };
    cam->fovy_deg = c->fovy;
}

// The overrides' lists for the split (the stage's table entry), the config's view of it.
static ModelsSplit split_for(const NvVoidConfig *c, s32 show)
{
    const TabEntry *t = D.key[0] ? tab_find(D.key, false) : NULL;
    ModelsSplit sp;
    memset(&sp, 0, sizeof sp);
    sp.mode = show == NV_VOID_BG_ONLY ? MODELS_SPLIT_BG : show == NV_VOID_SOLO ? MODELS_SPLIT_SOLO : MODELS_SPLIT_STAGE;
    sp.solo = c->solo, sp.hw = D.hw;
    if (t) sp.force_stage = t->stage, sp.nstage = t->nstage, sp.force_bg = t->bg, sp.nbg = t->nbg;
    return sp;
}

void nightvoid_stage_split(const char *key, f32 hw, ModelsSplit *out)
{
    const TabEntry *t = key && key[0] ? tab_find(key, false) : NULL;
    memset(out, 0, sizeof *out);
    out->mode = MODELS_SPLIT_STAGE, out->hw = hw;
    if (t) out->force_stage = t->stage, out->nstage = t->nstage, out->force_bg = t->bg, out->nbg = t->nbg;
}

void nightvoid_pre_frame(Models *m, const FSession *s)
{
    D.drew = false;
    if (!m || !s || s->st.phase != SESSION_RESULTS || !session_night(&s->st) || !nightrec_ready(s) || nightvar_pick(s) != NV_VOID) return;
    if (!D.picked || D.match != s->st.match_count || D.seed != s->st.seed) pick_windows(s), D.cur_win = -1, D.ncat = 0;
    if (!D.nw) return;
    {   // the stage's key (the table's), from the match's stage
        char key[64];
        if (models_stage_key(s->content, s->st.desc.stage, key, sizeof key) && strcmp(key, D.key)) snprintf(D.key, sizeof D.key, "%s", key), D.ncat = 0, models_stage_split_reset();
    }
    // the window on show and its tick: normal speed, one World tick a results tick; the windows one after the other, looping
    u32 total = 0;
    for (s32 i = 0; i < D.nw; i++) total += D.w[i].end - D.w[i].start;
    f32 dur[NV_MAX_WIN];
    for (s32 i = 0; i < D.nw; i++) dur[i] = (f32)(D.w[i].end - D.w[i].start);
    u32 x = (u32)nightbeat_warp(NB_KEY_WINDOWS, (f32)s->st.timer, dur, D.nw) % (total ? total : 1u);   // (the windows' cuts on the jingle's cue beats: nightbeat.h)
    s32 wi = 0;
    for (; wi < D.nw - 1 && x >= D.w[wi].end - D.w[wi].start; wi++) x -= D.w[wi].end - D.w[wi].start;
    const u32 len = D.w[wi].end - D.w[wi].start;
    if (!D.w[wi].ready && !measure(s, wi)) return;
    if (!seek(wi, D.w[wi].start + x)) return;
    const MatchAssets *as = nightrec_assets();
    if (!as || as != fsession_match_assets(s)) return;
    const NvVoidConfig *c = nightvoid_config();
    s32 show = c->show;
    if (getenv("SM_VOID_SHOW")) show = atoi(getenv("SM_VOID_SHOW"));   // dev: a view of the studio's
    NvVoidConfig cd = *c;
    c = &cd;
    CameraPersp cam = { 0 };
    camera_of(&D.w[wi], &cam);
    const f32 aspect = (f32)NV_W / (f32)NV_H;
    if (!D.col) D.col = mesh_target_create(NV_W, NV_H);
    if (!D.col) return;
    ModelsSplit sp = split_for(c, show);
    if (show != NV_VOID_WITH_BG) models_set_stage_split(&sp);
    mesh_target_begin(D.col, 0.0F, 0.0F, 0.0F);
    const bool drew = models_draw_scene_world(m, s, &D.cur->world, NULL, 1.0F, &cam, aspect, NV_W, NV_H, 0);
    mesh_target_end(D.col);
    if (show != NV_VOID_WITH_BG) {
        D.ncat = (s32)models_stage_split_parts(D.cat, MODELS_SPLIT_CAT);
        models_set_stage_split(NULL);
    }
    if (!drew) return;
    D.drew = true;
    const f32 fin = (f32)x / (f32)NV_FADE, fout = (f32)(len - x) / (f32)NV_FADE;
    D.fade = fin < fout ? fin : fout;
    D.fade = D.fade > 1.0F ? 1.0F : D.fade < 0.0F ? 0.0F : D.fade;
    if (D.logged_win != wi || D.logged_match != s->st.match_count) {
        D.logged_win = wi, D.logged_match = s->st.match_count;
        s32 nbg = 0;
        for (s32 i = 0; i < D.ncat; i++) nbg += D.cat[i].bg;
        SDL_Log("nightvoid: window %d (World ticks %u..%u) on %s, the %s edge, eye (%.1f %.1f %.1f); %d parts, %d background", (int)wi + 1, (unsigned)D.w[wi].start,
                (unsigned)D.w[wi].end, D.key, D.w[wi].sign < 0 ? "left" : "right", (double)D.w[wi].eye[0], (double)D.w[wi].eye[1], (double)D.w[wi].eye[2],
                (int)D.ncat, (int)nbg);
        char buf[900];
        size_t o = 0;
        for (s32 i = 0; i < D.ncat && o + 24 < sizeof buf; i++)
            if (D.cat[i].bg) o += (size_t)snprintf(buf + o, sizeof buf - o, "%s%u%s", o ? " " : "", (unsigned)D.cat[i].id, D.cat[i].bg_auto && !D.cat[i].bg_geom ? "" : "*");
        buf[o] = 0;
        SDL_Log("nightvoid: background parts (* by geometry or forced): %s", buf);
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
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kBlitGLSL, false, NULL, "night void")) {
        SDL_Log("nightvoid: the blit didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.prog, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nightvoid_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!D.drew || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    const f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };   // top left, top right, bottom right, bottom left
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

void nightvoid_shutdown(void)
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
