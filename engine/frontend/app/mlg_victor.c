// mlg_victor.c — see mlg_victor.h. The winner's scene of the MLG theme's results screen.
//
// THE PLAN (once per match, from the cinematic's end; one step a frame): the winners (place 0: a lone winner, or a tie's / a team's side by side), each
// one's resolved select-pose spec and motion lengths (models_victor_prepare, asked until the model is in), the winners' heights and the stage's floor from
// the match's own log (nightrec_sim_at at three ticks: the Sim is this module's copy, the session's World is never touched), and from the pose's length
// the tick of the camera's jump.
// THE FRAME (mlgvictor_draw, a pure function of the results tick): background, silhouette, rim glow, the winners (the select screen's sequence stepped
// from tick 0 to the tick, incrementally), the jump's effects, the name and the strip of numbers.
#include "mlg_victor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bakedart.h"
#include "bakeseq.h"
#include "brawl_fighters.h"
#include "camera.h"
#include "css/look.h"
#include "css/cssview.h"
#include "gameend.h"
#include "mesh.h"
#include "nightrec.h"
#include "sm_assets.h"
#include "sm_path.h"
#include "sm_player.h"
#include "results_pool.h"
#include "stagemod.h"
#include "suitdraw.h"
#include "theme.h"
#include "themebd.h"
#include "themeview.h"
#include "tri2d.h"
#include "ui_render.h"

// ---- the look (the tunables) -------------------------------------------------------------------------------------------------
#define MV_FOVY 34.0F            // the lens (degrees, vertical)
#define MV_PUNCH_FOV 15.0F       // the jump's extra field of view that settles over MV_PUNCH_TICKS
#define MV_A_DIST0 3.5F          // the worm's eye view: the camera's distance (body heights) at the start ...
#define MV_A_DIST1 1.9F          // ... and at the pose's end
#define MV_A_EYE0 0.03F          // its height above the floor at the start, in body heights ...
#define MV_A_EYE1 0.12F          // ... and at the end
#define MV_A_AT0 0.10F           // the point it looks at, in body heights: at the start (nearly along the floor) ...
#define MV_A_AT1 0.62F           // ... and at the end (tilted up at the body)
#define MV_B_SWAY_DEG 16.0F      // the hold's sway about the head, degrees each way
#define MV_B_SWAY_S 13.0F        // seconds a sway takes
#define MV_B_SIDE 0.10F          // the camera's offset to the side at the jump (body heights)
#define MV_SPACING 1.25F         // winners side by side: the gap between their reaches
#define MV_HEAD_FILL 0.46F       // the close shot: the head's share of the screen's height
#define MV_HEAD_AIR 0.12F        // ... and the air above the hat, as a share of the screen's height
#define MV_NSPRITE 8             // the spinning pictures
#define MV_NBURST 40             // the burst of the rain's drops
#define MV_NRAY 12               // the rays
#define MV_NAME_H 26.0F          // the name's height (UI units, the screen is 180 high)
#define MV_NPIC_MAX 12

// ---- state ----------------------------------------------------------------------------------------------------------------
typedef struct Win {
    s32 port, game, kind, costume;
    bool themed;
    char id[48];
    char spec_id[48];        // the portrait_bake.toml key ("rex:<name>" for a Brawl mod)
    char label[48];
    BakeSpec spec;           // asked for (bakedart_spec), then resolved
    BakeSeqLens lens;
    f32 top, head, radius;   // the wait pose's extent in the model's units: its highest vertex (the hat's top), its head joint, its reach
    bool have_spec, ready;   // the spec is read / the model is in and measured
    BakeSeq q;               // the select screen's sequence, stepped from tick 0 to qt
    u32 qt;
    bool q_ok;
    BakeSpec tspec;          // while a taunt plays: the spec with its select motion
    BakeSeqLens tlens;
    bool in_taunt;
    u32 taunt_seen;          // the taunt record (its start tick) last started
    u32 pose_end;            // the tick the select motion ends (0: none)
    f32 height;              // the body's height in the stage's units
    f32 k;                   // model units to stage units
    f32 x;                   // where it stands
    struct Fit {             // the face at three ticks (model units, measured from the drawn pose): where its eyes are, the way it looks
        bool ok, seen;       // seen: the anchor's glasses were drawn on the pose
        u32 tick;
        f32 eye[3], fwd[3];
    } fit[3];
} Win;

static struct {
    bool on;
    u32 match, seed;
    const FSession *s;
    Models *m;
    s32 nw;
    Win w[SESSION_MAX_PLAYERS];
    s32 step;                // the plan's step
    Sim *sim;                // the match's world at a late tick: the stage
    f32 hs[3][SESSION_MAX_PLAYERS];
    s32 nsamp;
    bool stage_ok;
    f32 top_s, head_s;       // the tallest winner's hat top and head joint, above the floor, in stage units
    f32 fy, fx, fw;          // the main floor: height, middle, width
    f32 sc;                  // the stage's units to canonical
    f32 hjf, hmax;               // head height over (wait top - head joint): 2 for a joint at the head's middle, 1.6 for SSB64's (at the neck); and its most, of the top
    f32 top_w;               // the wait pose's top (stage units)
    f32 cl_top, cl_x, cl_xm, cl_z;   // the close shot's pose, measured from the drawn model at the shot's own tick: its top, and the middle of its top quarter (x, z; cl_xm off the winner cl_w's own x); 0: not measured
    s32 cl_w;
    f32 cl_yaw;              // the way the close shot's face looks (about the vertical; 0: at the camera's front)
    f32 cl_ey;               // the eyes' height above the floor (stage units)
    bool ready, final;       // final: planned (or checked) with the results' places
    u32 jump;
    bool jump_known;
    u32 delay, tries;        // the glasses' place waits for the suits' build (asked for at the first measure): frames to the next try, tries made
    char bd[64];             // the theme's background's id
} V;
static struct {   // the pictures: loaded once, kept across matches
    MeshImage *white;
    MeshImage *pic[MV_NPIC_MAX];
    f32 pic_aspect[MV_NPIC_MAX];
    s32 npic;
    MeshImage *hit;
    f32 hit_aspect;
    bool pics_tried;
} P;

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static f32 unit(u32 a, u32 b, u32 c) { return (f32)(mix32(a * 0x9E3779B1u ^ mix32(b * 0x85EBCA6Bu + c)) >> 8) / (f32)(1u << 24); }
static f32 clamp01(f32 x) { return x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x; }
static f32 smooth(f32 x) { x = clamp01(x); return x * x * (3.0F - 2.0F * x); }
static f32 lerp(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

// ---- the pictures (data_night/themes/mlg/media/img: the importer's, never shipped) -----------------------------------------------------
static bool find_dir(char *out, size_t n)
{
    char base[1024], nbase[1024], ubase[1024];   // (the samples', the night pack's: sm_path.h, the user's content folder's)
    const char *roots[3] = { theme_sample_dir(base, sizeof base), theme_night_dir(nbase, sizeof nbase), theme_user_dir("", ubase, sizeof ubase) };
    for (int i = 0; i < 3; i++) {
        if (!roots[i] || !roots[i][0]) continue;
        snprintf(out, n, "%s/mlg/media/img", roots[i]);
        SDL_PathInfo info;
        if (SDL_GetPathInfo(out, &info) && info.type == SDL_PATHTYPE_DIRECTORY) return true;
    }
    return false;
}

static MeshImage *load_png(const char *path, f32 *aspect)
{
    SDL_Surface *sf = SDL_LoadPNG(path);
    SDL_Surface *rgba = sf ? SDL_ConvertSurface(sf, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(sf);
    if (!rgba) return NULL;
    const int w = rgba->w, h = rgba->h;
    u8 *px = malloc((size_t)w * (size_t)h * 4);
    if (!px) {
        SDL_DestroySurface(rgba);
        return NULL;
    }
    for (int y = 0; y < h; y++) memcpy(px + (size_t)y * (size_t)w * 4, (const u8 *)rgba->pixels + (size_t)y * (size_t)rgba->pitch, (size_t)w * 4);
    SDL_DestroySurface(rgba);
    RmImage im = { (u32)w, (u32)h, px };
    MeshImage *img = mesh_image_upload(&im, true, false);
    free(px);
    if (img && aspect) *aspect = (f32)w / (f32)h;
    return img;
}

static void pics_load(void)
{
    if (P.pics_tried) return;
    P.pics_tried = true;
    RmImage one = { 1, 1, (u8[4]){ 255, 255, 255, 255 } };
    P.white = mesh_image_upload(&one, false, false);
    char dir[1100];
    if (!find_dir(dir, sizeof dir)) {
        SDL_Log("mlg victor: no mlg/media/img (data_night/themes, or the content folder): the effects draw without pictures");
        return;
    }
    static const char *const kName[] = { "mlg_logo", "illuminati", "dorito", "doritos_bag", "mountain_dew", "joint", "sunglasses" };
    char path[1300];
    for (size_t i = 0; i < SM_ARRAY_COUNT(kName) && P.npic < MV_NPIC_MAX; i++) {
        snprintf(path, sizeof path, "%s/%s.png", dir, kName[i]);
        P.pic[P.npic] = load_png(path, &P.pic_aspect[P.npic]);
        if (P.pic[P.npic]) P.npic++;
    }
    snprintf(path, sizeof path, "%s/hit_marker.png", dir);
    P.hit = load_png(path, &P.hit_aspect);
}

// ---- the plan ------------------------------------------------------------------------------------------------------------------
static u64 seq_key(const Win *w) { return (u64)(u32)w->game << 40 | (u64)(u32)w->kind << 16 | (u64)(u32)w->costume << 1 | (w->themed ? 1u : 0u); }

// The select clip's start: the still's first frame, then pressed (the select motion plays at once).
static void seq_start(Win *w)
{
    const u64 key = seq_key(w);
    bake_seq_reset(&w->q, key);
    bake_seq_step(&w->q, &w->spec, &w->lens, key, true, false, 0.0F);
    bake_seq_step(&w->q, &w->spec, &w->lens, key, true, true, 0.0F);
    w->qt = 0, w->q_ok = true, w->in_taunt = false, w->taunt_seen = 0;
}

// The tick the select motion ends (a scratch run of the same stepping): the first at which the sequence leaves BSEQ_SELECTING.
static u32 pose_end_of(const Win *w)
{
    BakeSeq q;
    const u64 key = seq_key(w);
    bake_seq_reset(&q, key);
    bake_seq_step(&q, &w->spec, &w->lens, key, true, false, 0.0F);
    bake_seq_step(&q, &w->spec, &w->lens, key, true, true, 0.0F);
    if (q.phase != BSEQ_SELECTING) return 0;
    for (u32 n = 1; n < 4000; n++) {
        bake_seq_step(&q, &w->spec, &w->lens, key, true, true, 1.0F);
        if (q.phase != BSEQ_SELECTING) return n;
    }
    return 0;
}

// The drawn pose at results tick `tick` (the model's units), measured by a scratch run of the same stepping: the vertices' box, the middle of its top quarter, and the
// glasses the anchor puts on it (where, which way they look, how wide).
typedef struct Meas {
    f32 mn[3], mx[3], xt, zt;
    bool gseen, ready;
    f32 gpos[3], gfwd[3], gup[3], gw;
} Meas;
static bool measure_at(const Win *w, u32 tick, Meas *o)
{
    BakeSeq q;
    const u64 key = seq_key(w);
    bake_seq_reset(&q, key);
    bake_seq_step(&q, &w->spec, &w->lens, key, true, false, 0.0F);
    bake_seq_step(&q, &w->spec, &w->lens, key, true, true, 0.0F);
    for (u32 n = 0; n < tick && n < 4000u; n++) bake_seq_step(&q, &w->spec, &w->lens, key, true, true, 1.0F);
    memset(o, 0, sizeof *o);
    suitdraw_glasses_carry(true);
    suitdraw_glasses_probe(true);
    const bool ok = models_victor_extent(V.m, w->game, w->kind, w->costume, &w->spec, &q, o->mn, o->mx, &o->xt, &o->zt) && o->mx[1] > o->mn[1];
    o->gseen = suitdraw_glasses_seen(o->gpos, o->gfwd, o->gup, &o->gw);
    o->ready = suitdraw_glasses_ready();
    suitdraw_glasses_probe(false);
    return ok;
}

// The face at a measured pose: the anchor's glasses when they sit on the upper body (inside the box, in its top 45%), else where a head would be (the top's middle, a
// head's height below it). The eyes' place, the way they look (the anchor's, else the front) and the glasses' width, a share of the head's height.
static void fit_of(const Win *w, const Meas *m, u32 tick, struct Fit *f)
{
    const f32 T = m->mx[1];
    const f32 hh = fminf(fmaxf(V.hjf * (w->top - w->head), 0.36F * w->top), V.hmax * w->top);
    f->ok = true, f->seen = m->ready, f->tick = tick;
    const bool on = m->gseen;   // (the eyes are the anchor's, wherever the silhouette's top is)
    f->fwd[0] = f->fwd[1] = 0.0F, f->fwd[2] = 1.0F;
    if (m->gseen) {
        for (int j = 0; j < 3; j++) f->fwd[j] = m->gfwd[j];
        f->fwd[1] = 0.0F;   // (which way it looks about the vertical)
        const f32 l = sqrtf(f->fwd[0] * f->fwd[0] + f->fwd[2] * f->fwd[2]);
        if (l > 0.3F) f->fwd[0] /= l, f->fwd[2] /= l;
        else f->fwd[0] = 0.0F, f->fwd[2] = 1.0F;   // (looking up or down)
    }
    if (on) {
        for (int j = 0; j < 3; j++) f->eye[j] = m->gpos[j];
    } else {
        f->eye[0] = m->xt + f->fwd[0] * 0.35F * hh, f->eye[1] = T - 0.42F * hh, f->eye[2] = m->zt + f->fwd[2] * 0.35F * hh;
    }
}

// The fighter's portrait_bake.toml table, as the select screen resolves it (bakedart_spec once the portraits are up, else the file read here: a session that
// never opened the select screen's baked portraits, a quick match).
static bool spec_of(const Win *w, BakeSpec *out)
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
        if (!ok) SDL_Log("mlg victor: %s: %s", path, err);
    }
    if (!ok) return false;
    *out = bake_spec_resolve(&specs, w->game, w->spec_id, cos);
    return true;
}

static void add_winner(const FSession *s, s32 p)
{
    const FsState *st = &s->st;
    const MatchSlot *sl = &st->desc.slot[p];
    Win *w = &V.w[V.nw++];
    memset(w, 0, sizeof *w);
    w->port = p, w->game = sl->game, w->kind = sl->kind, w->costume = sl->costume < 0 ? 0 : sl->costume, w->themed = (sl->flags & MSLOT_THEME) != 0;
    const Manifest *mf = s->content ? s->content->manifest : NULL;
    snprintf(w->id, sizeof w->id, "%s", mf && sl->fighter >= 0 && sl->fighter < mf->count ? mf->f[sl->fighter].id : "");
    const s32 fr = session_roster_find(s->content, w->game, w->kind);
    if (!(fr >= 0 && brawl_mod_spec_id(w->kind, s->content->roster[fr].label, w->spec_id, sizeof w->spec_id)))
        snprintf(w->spec_id, sizeof w->spec_id, "%s", w->id);
    snprintf(w->label, sizeof w->label, "%s", session_slot_label(s->content, sl));
}

static void plan_winners(const FSession *s)
{
    const FsState *st = &s->st;
    V.nw = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && V.nw < SESSION_MAX_PLAYERS; p++) {   // the winner and whoever shares first place (the places are final in the results only)
        const MatchSlot *sl = &st->desc.slot[p];
        if (!sl->active) continue;
        if (p != (s32)st->stats.winner && (st->phase != SESSION_RESULTS || st->stats.place[p] != 0)) continue;
        add_winner(s, p);
    }
}


// The main floor of the stage in the Sim's world: the longest solid floor, its middle and height there.
static void floor_of(const World *wd)
{
    const Stage *st = world_stage(wd);
    V.stage_ok = false;
    if (!st) return;
    f32 best = 0.0F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            const f32 len = fabsf(b.x - a.x);
            if ((stage_line_flags(st, l, i) & SM_SURF_PASS) || len <= best) continue;
            best = len, V.fx = 0.5F * (a.x + b.x), V.fy = 0.5F * (a.y + b.y), V.fw = len, V.stage_ok = true;
        }
    }
}

static void plan_step(Models *m, const FSession *s)
{
    if (V.ready) return;
    pics_load();
    // 1: the winners and their specs
    if (!V.nw) plan_winners(s);
    bool all = V.nw > 0;
    for (s32 i = 0; i < V.nw; i++) {
        Win *w = &V.w[i];
        if (!w->have_spec) w->have_spec = spec_of(w, &w->spec);
        if (w->have_spec && !w->ready) {
            w->spec.spin = false;   // (the turntable is the select screen's; the scene turns the camera)
            w->ready = models_victor_prepare(m, w->game, w->kind, w->costume, &w->spec, &w->lens, &w->top, &w->radius, &w->head);
            if (w->ready) w->pose_end = pose_end_of(w), seq_start(w);
        }
        all &= w->ready;
    }
    // 2: the heights and the stage, one sample a frame from the match's log
    const bool log_ok = nightrec_ready(s) && nightrec_assets() && nightrec_assets() == fsession_match_assets(s);
    if (V.nsamp < 3 && log_ok) {
        if (!V.sim) V.sim = calloc(1, sizeof(Sim));
        const u32 t0 = nightrec_t0(), len = nightrec_len();
        static const f32 kAt[3] = { 0.35F, 0.60F, 0.88F };
        if (V.sim && len > 8u && nightrec_sim_at(V.sim, t0 + (u32)((f32)(len - 1u) * kAt[V.nsamp]))) {
            for (s32 i = 0; i < V.nw; i++) {
                Vec3 c;
                f32 h = 0.0F;
                V.hs[V.nsamp][i] = gameend_body_box(&V.sim->world, V.w[i].port, 1.0F, &c, &h) ? h : 0.0F;
            }
        }
        V.nsamp++;
        if (V.nsamp == 3 && V.sim) floor_of(&V.sim->world);
    }
    const bool sampled = V.nsamp >= 3 || !log_ok;
    if (!all || !sampled) {
        static u32 stuck;
        if (++stuck % 300u == 1u)
            SDL_Log("mlg victor: waiting (%d winner(s): %s%s; samples %d, log %s)", (int)V.nw, V.nw && V.w[0].have_spec ? "spec" : "no spec",
                    V.nw && V.w[0].ready ? ", model ready" : ", model not ready", (int)V.nsamp, log_ok ? "ok" : "missing");
        return;
    }
    if (!V.stage_ok) {   // no log: the live results World's own floor (the long flat one)
        floor_of(&s->sim.world);
        if (!V.stage_ok) V.fx = 0.0F, V.fy = 0.0F, V.fw = 100.0F;
    }
    const World *wd = V.sim && log_ok ? &V.sim->world : &s->sim.world;
    const MatchAssets *as = world_assets(wd);
    V.sc = as && as->stage_game ? sm_game_scale(as, as->stage_game, wd->rules.xg_size) : 1.0F;
    if (V.sc <= 0.0F) V.sc = 1.0F;
    SDL_Log("mlg victor: scale %.5f, top %.3f head %.3f (ratio %.3f) radius %.3f, fw %.1f", (double)V.sc, (double)V.w[0].top, (double)V.w[0].head, (double)(2.0F * (V.w[0].top - V.w[0].head) / V.w[0].top), (double)V.w[0].radius, (double)V.fw);
    if (V.delay) {
        V.delay--;
        return;
    }
    V.top_s = V.head_s = V.cl_top = 0.0F, V.cl_w = 0;
    u32 jump = 0;
    for (s32 i = 0; i < V.nw; i++) {
        Win *w = &V.w[i];
        f32 h = log_ok ? fmaxf(V.hs[0][i], fmaxf(V.hs[1][i], V.hs[2][i])) : 0.0F;   // (the tallest of the samples: a crouch or a hit at one of them is lower)
        if (h < 1e-3F) h = V.fw * 0.06F;   // (no body to measure: a share of the floor)
        w->height = h;
        w->k = h / w->top;   // (the body's height from the Sim over the model's measured one)
        // (a hurtbox far off the visible body, Kirby's round one, would blow the model up: kept near the model's own size, which the match draws at 1 in stage units)
        w->k = fminf(fmaxf(w->k, w->game == MGAME_SSB64 ? 0.5F : 0.75F), w->game == MGAME_SSB64 ? 0.9F : 1.0F);
        jump = jump > w->pose_end ? jump : w->pose_end;
    }
    for (s32 i = 0; i < V.nw; i++) {
        const f32 tp = V.w[i].top * V.w[i].k;
        if (tp > V.top_s) V.top_s = tp, V.head_s = V.w[i].head * V.w[i].k;
    }
    V.jump = jump < MV_JUMP_MIN ? MV_JUMP_MIN : jump > MV_JUMP_MAX ? MV_JUMP_MAX : jump;
    V.jump_known = true;
    V.top_w = V.top_s, V.hjf = V.w[0].game == MGAME_SSB64 ? 1.6F : 2.0F, V.hmax = V.w[0].game == MGAME_SSB64 ? 0.62F : 0.50F;
    // The poses the shots frame, measured from the drawn model at their own ticks (the late pose before the jump, and the close shot's): a leap, a bow, arms
    // up or a round body put the head elsewhere than the wait pose has it. Nothing drawn: the wait pose's.
    for (s32 i = 0; i < V.nw; i++) {
        Win *w = &V.w[i];
        Meas a, b, z;
        const u32 ta = V.jump > 20u ? V.jump - 20u : V.jump / 2u, tb = V.jump + 30u;
        const bool mz = measure_at(w, 0u, &z);
        if (mz) fit_of(w, &z, 0u, &w->fit[0]);
        if (mz && measure_at(w, ta, &a) && measure_at(w, tb, &b)) {   // (a wait pose far taller than the poses drawn, Kirby's: the shots frame the poses)
            const f32 mt = fmaxf(z.mx[1], fmaxf(a.mx[1], b.mx[1]));
            if (V.nw == 1 && mt > 1e-3F && w->top > 1.7F * mt) {
                const f32 low = w->k * mt;
                V.top_w = V.top_s = low;
                V.head_s = fminf(V.head_s, low * 0.9F);
                SDL_Log("mlg victor: %s wait top %.1f over the poses' %.1f: the shots frame the poses", w->id, (double)w->top, (double)mt);
            }
        }
        if (measure_at(w, ta, &a)) {
            fit_of(w, &a, ta, &w->fit[1]);
            V.top_s = fmaxf(V.top_s, w->k * fminf(a.mx[1], 2.2F * w->top));
        }
        if (measure_at(w, tb, &b)) {
            fit_of(w, &b, tb, &w->fit[2]);
            const f32 c = w->k * fminf(b.mx[1], 2.2F * w->top);
            if (c > V.cl_top) {
                const struct Fit *f = &w->fit[2];
                V.cl_top = c, V.cl_x = 0.0F, V.cl_xm = w->k * f->eye[0], V.cl_z = w->k * f->eye[2], V.cl_ey = w->k * f->eye[1], V.cl_w = i;
                V.cl_yaw = V.nw == 1 ? atan2f(f->fwd[0], f->fwd[2]) : 0.0F;
            }
        }
    }
    bool seen = true;
    for (s32 i = 0; i < V.nw; i++) seen &= V.w[i].fit[0].seen && V.w[i].fit[1].seen && V.w[i].fit[2].seen;
    if (!seen && suitdraw_on() && V.tries < 40u) {   // (a suit asked for the first time builds in the background: measured again in a few frames)
        V.tries++, V.delay = 12u;
        return;
    }
    // where they stand: side by side about the floor's middle
    f32 reach = 0.0F;
    for (s32 i = 0; i < V.nw; i++) reach = fmaxf(reach, V.w[i].radius * V.w[i].k * (V.w[i].spec.nbody ? 2.0F : 1.0F));
    for (s32 i = 0; i < V.nw; i++) V.w[i].x = V.fx + ((f32)i - 0.5F * (f32)(V.nw - 1)) * 2.0F * reach * MV_SPACING;
    if (V.cl_top > 0.0F) V.cl_x = V.w[V.cl_w].x + V.cl_xm;
    V.ready = true;
    SDL_Log("mlg victor: %d winner(s), pose ends at tick %u, the jump at %u; floor y %.1f x %.1f, first height %.1f (k %.3f)", (int)V.nw,
            (unsigned)jump, (unsigned)V.jump, (double)V.fy, (double)V.fx, (double)V.w[0].height, (double)V.w[0].k);
}

static void forget_match(void)
{
    free(V.sim);
    memset(&V, 0, sizeof V);
}

void mlgvictor_pre_frame(Models *m, const FSession *s)
{
    const bool in = s && s->st.cine_end && s->st.room.night && s->st.stats.winner < SESSION_MAX_PLAYERS &&
                    (s->st.phase == SESSION_RESULTS || (s->st.phase == SESSION_MATCH && s->st.timer));
    if (!in) {
        if (V.on) forget_match();
        return;
    }
    if (!V.on || V.match != s->st.match_count) {
        forget_match();
        V.on = true, V.match = s->st.match_count, V.seed = s->st.seed;
    }
    if (s->st.phase == SESSION_RESULTS && !V.final) {   // planned in the match on the winner alone; the results' places say who shares it
        V.final = true;
        u32 want = 0, have = 0;
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
            if (s->st.desc.slot[p].active && (p == (s32)s->st.stats.winner || s->st.stats.place[p] == 0)) want |= 1u << p;
        for (s32 i = 0; i < V.nw; i++) have |= 1u << V.w[i].port;
        if (V.nw && want != have) {
            forget_match();
            V.on = true, V.match = s->st.match_count, V.seed = s->st.seed, V.final = true;
        }
    }
    V.s = s, V.m = m;
    plan_step(m, s);
}

s32 mlgvictor_jump_tick(const FSession *s)
{
    return V.on && V.ready && s && V.match == s->st.match_count ? (s32)V.jump : -1;
}

// ---- the sequence at a tick ------------------------------------------------------------------------------------------------------
static const char *const kTaunt[4] = { "", "appeal_hi", "appeal_s", "appeal_lw" };

// Steps winner w's sequence to results tick t: incremental (a seek back starts over). The winner's taunt (PartyState.rtaunt: the D-pad edge) restarts the
// select track with its motion once the jump is past.
static void seq_to(Win *w, const FSession *s, u32 t)
{
    if (!w->q_ok || t < w->qt) seq_start(w);
    const u64 key = seq_key(w);
    u32 guard = 0;
    while (w->qt < t && guard++ < 4000u) {
        const u32 n = ++w->qt;
        if (w->port == (s32)s->st.stats.winner && n >= V.jump) {
            u32 age = 0;
            const s32 kind = party_results_taunt(&s->st.party, n, &age);
            if (kind != RTAUNT_NONE && age == 0 && w->taunt_seen != n) {   // a taunt begins on this tick
                w->taunt_seen = n;
                BakeSpec ts = w->spec;
                snprintf(ts.select, sizeof ts.select, "%s", kTaunt[kind]);
                ts.select_idle[0] = 0;
                BakeSeqLens tl = w->lens;
                if (V.m && models_victor_prepare(V.m, w->game, w->kind, w->costume, &ts, &tl, &(f32){ 0 }, &(f32){ 0 }, &(f32){ 0 })) {
                    w->tspec = ts, w->tlens = tl, w->in_taunt = true;
                    bake_seq_step(&w->q, &w->spec, &w->lens, key, true, false, 1.0F);
                    bake_seq_step(&w->q, &w->tspec, &w->tlens, key, true, true, 0.0F);
                    continue;
                }
            }
        }
        bake_seq_step(&w->q, w->in_taunt ? &w->tspec : &w->spec, w->in_taunt ? &w->tlens : &w->lens, key, true, true, 1.0F);
    }
}

// ---- the camera ----------------------------------------------------------------------------------------------------------------------
typedef struct Cam { CameraPersp cp; Vec3 head; f32 punch; f32 shake; } Cam;

static Vec3 mvec3(f32 x, f32 y, f32 z) { return (Vec3){ x, y, z }; }

// The camera at results tick t, in the stage's units about the winners' group (middle cx, feet at the floor fy, height Hg, aspect).
static Cam camera_at(u32 t, f32 aspect, f32 Hg, f32 cx, f32 groupw)
{
    Cam c;
    memset(&c, 0, sizeof c);   // (CameraPersp.up: zero is the default)
    const f32 th = tanf(0.5F * MV_FOVY * 0.017453292F);
    const f32 dh = 0.5F * groupw * 1.12F / (th * aspect);   // the group's width fits
    const f32 fy = V.fy;
    const f32 jt = (f32)V.jump;
    const f32 sec = (f32)t / 60.0F;
    c.punch = c.shake = 0.0F;
    c.head = mvec3(cx, fy + V.head_s, 0.0F);
    c.cp.fovy_deg = MV_FOVY;
    if (t < V.jump) {   // the worm's eye view: near the floor, tilting up and closing in
        const f32 u = smooth((f32)t / jt);
        const f32 d = fmaxf(lerp(MV_A_DIST0, MV_A_DIST1, u) * Hg, dh);
        const f32 side = lerp(0.20F, 0.10F, u) * Hg;
        c.cp.eye = mvec3(cx + side, fy + lerp(MV_A_EYE0, MV_A_EYE1, u) * Hg, d);
        c.cp.at = mvec3(cx, fy + lerp(MV_A_AT0, MV_A_AT1, u) * Hg, 0.0F);
        return c;
    }
    // the jump: head level, close, the whole head in view (its top, the hat's, MV_HEAD_AIR below the top of the picture); then the hold's sway about the head
    const f32 into = (f32)(t - V.jump);
    const f32 sway = MV_B_SWAY_DEG * 0.017453292F * sinf(6.2831853F * (sec - jt / 60.0F) / MV_B_SWAY_S);
    // the head (hat to chin): twice the hat's top above the head joint, kept to a plausible share of the body (a joint measured in other units than the
    // vertices, SSB64's, or one far from the head's middle would throw the framing off)
    // (of the drawn pose at this tick, not the wait pose's: a bow, a lean, a jump or a round body puts the head elsewhere)
    const f32 top_s = V.cl_top > 0.0F ? V.cl_top : V.top_s, head_s = V.head_s, cz = V.cl_top > 0.0F ? V.cl_z : 0.0F;
    if (V.nw == 1 && V.cl_top > 0.0F) cx = V.cl_x;
    // From the pose's top down to where its head's bottom is: the wait pose's head height below the wait top, carried down with a pose that is lower (a bow, a
    // crouch) and not up with one that has something raised above the head (a cannon, a sword).
    const f32 headh = fminf(fmaxf(V.hjf * (V.top_w - head_s), 0.36F * V.top_w), V.hmax * V.top_w);
    const f32 low = fminf(top_s - V.top_w, 0.0F);
    const f32 hf = fmaxf(top_s - (V.top_w + low - headh), headh);   // the head's, hat and raised things above it included
    const f32 vh = 0.5F * hf / MV_HEAD_FILL;                                 // half the picture's height: the head and what is above it fill MV_HEAD_FILL
    const f32 d0 = fmaxf(vh / th, dh);
    const f32 yc = fy + top_s + MV_HEAD_AIR * 2.0F * vh - vh;               // the picture's middle: MV_HEAD_AIR of the picture above the top
    const f32 d = d0 * (1.0F + 0.04F * sinf(6.2831853F * (sec - jt / 60.0F) / (MV_B_SWAY_S * 0.7F)));
    const f32 yaw = V.cl_yaw + sway + atan2f(MV_B_SIDE * Hg, d0);   // (on the side the face looks to)
    c.head = V.cl_top > 0.0F ? mvec3(cx, fy + V.cl_ey, cz) : mvec3(cx, fy + head_s, cz);   // (the eyes: the hit marker's centre is open)
    c.cp.at = mvec3(cx, yc, cz);
    c.cp.eye = mvec3(cx + d * sinf(yaw), yc, cz + d * cosf(yaw));
    c.punch = into < (f32)MV_PUNCH_TICKS ? 1.0F - into / (f32)MV_PUNCH_TICKS : 0.0F;
    c.punch *= c.punch;
    c.shake = c.punch;
    c.cp.fovy_deg = MV_FOVY + MV_PUNCH_FOV * c.punch;
    if (c.shake > 0.0F) {   // the shake, a little in all directions
        const f32 a = 0.06F * Hg * c.shake;
        c.cp.eye.x += a * (unit(V.match, t, 1u) - 0.5F) * 2.0F, c.cp.eye.y += a * (unit(V.match, t, 2u) - 0.5F) * 2.0F;
        c.cp.at.x += a * (unit(V.match, t, 3u) - 0.5F), c.cp.at.y += a * (unit(V.match, t, 4u) - 0.5F);
    }
    return c;
}

// ---- 2D drawing in clip space of the whole frame --------------------------------------------------------------------------------------
static bool project(const f32 vp[16], Vec3 p, f32 aspect, f32 *sx, f32 *sy)
{
    const f32 cx = vp[0] * p.x + vp[4] * p.y + vp[8] * p.z + vp[12], cy = vp[1] * p.x + vp[5] * p.y + vp[9] * p.z + vp[13];
    const f32 cw = vp[3] * p.x + vp[7] * p.y + vp[11] * p.z + vp[15];
    if (cw <= 1e-4F) return false;
    *sx = cx / cw * aspect, *sy = cy / cw;
    return true;
}

// A turned quad (centre, half size in half-screen-heights, y up) from `tex` over `uv`, tinted mul / add.
static void quad(const MeshImage *tex, f32 cx, f32 cy, f32 hw, f32 hh, f32 ang, f32 aspect, const f32 mul[4], const f32 add[4], Tri2dBlend blend)
{
    const f32 cs = cosf(ang), sn = sinf(ang);
    const f32 ox[4] = { -hw, hw, hw, -hw }, oy[4] = { hh, hh, -hh, -hh };
    const f32 u[4] = { 0, 1, 1, 0 }, vv[4] = { 0, 0, 1, 1 };
    Tri2dVert c[4], out[6];
    for (int i = 0; i < 4; i++) {
        const f32 x = cx + ox[i] * cs - oy[i] * sn, y = cy + ox[i] * sn + oy[i] * cs;
        c[i] = (Tri2dVert){ x / aspect, y, u[i], vv[i], { mul[0], mul[1], mul[2], mul[3] }, { add[0], add[1], add[2], add[3] } };
    }
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) out[i] = c[idx[i]];
    tri2d_draw(tex, out, 6, blend);
}

// A triangle with a colour at each corner (positions in half-screen-heights).
static void tri(f32 x0, f32 y0, const f32 c0[4], f32 x1, f32 y1, const f32 c1[4], f32 x2, f32 y2, const f32 c2[4], f32 aspect, Tri2dBlend blend)
{
    const f32 z[4] = { 0, 0, 0, 0 };
    Tri2dVert v[3] = {
        { x0 / aspect, y0, 0, 0, { c0[0], c0[1], c0[2], c0[3] }, { z[0], z[1], z[2], z[3] } },
        { x1 / aspect, y1, 0, 0, { c1[0], c1[1], c1[2], c1[3] }, { z[0], z[1], z[2], z[3] } },
        { x2 / aspect, y2, 0, 0, { c2[0], c2[1], c2[2], c2[3] }, { z[0], z[1], z[2], z[3] } },
    };
    tri2d_draw(P.white, v, 3, blend);
}

static const f32 kRed[3] = { 1.0F, 0.12F, 0.10F }, kGreen[3] = { 0.15F, 1.0F, 0.30F }, kYellow[3] = { 1.0F, 0.90F, 0.20F }, kCyan[3] = { 0.20F, 0.90F, 1.0F };

// The rim glow: a red one on the winners' left and a green one on their right, as the cinematic's rim lights (behind them).
static void draw_rims(const f32 vp[16], f32 aspect, f32 Hg, f32 cx, f32 groupw, u32 t)
{
    const u32 into = t > V.jump ? t - V.jump : 0u;
    const f32 span = (f32)MV_FX_TICKS * 1.4F;
    const f32 a = t < V.jump || (f32)into >= span ? 0.0F : 0.7F * powf(1.0F - (f32)into / span, 1.5F) * smooth((f32)into / 3.0F);
    if (a <= 0.0F) return;
    f32 sx0, sy0, sx1, sy1, sx2, sy2;
    const f32 half = 0.5F * groupw + 0.10F * Hg;
    if (!project(vp, mvec3(cx - half, V.fy + 0.5F * Hg, 0), aspect, &sx0, &sy0) || !project(vp, mvec3(cx + half, V.fy + 0.5F * Hg, 0), aspect, &sx1, &sy1) ||
        !project(vp, mvec3(cx - half - 0.7F * Hg, V.fy + 0.5F * Hg, 0), aspect, &sx2, &sy2))
        return;
    const f32 wdt = fmaxf(fabsf(sx0 - sx2), 0.25F);
    const f32 pulse = 0.85F + 0.15F * sinf((f32)t * 0.21F);
    // Two soft bands, one each side of the winners, from past the top of the screen to past its bottom: a profile that is nothing at the outer edge, brightest at the
    // body and nothing again just inside it, so no edge of it shows anywhere.
    for (int side = 0; side < 2; side++) {
        const f32 *col = side ? kGreen : kRed;
        const f32 xb = side ? sx1 : sx0, dir = side ? 1.0F : -1.0F;
        const f32 pk[4] = { col[0] * a * pulse, col[1] * a * pulse, col[2] * a * pulse, a * pulse }, z[4] = { 0, 0, 0, 0 };
        const f32 x_out = xb + dir * wdt, x_in = xb - dir * wdt * 0.45F, y0 = -3.0F, y1 = 3.0F;
        tri(x_out, y0, z, xb, y0, pk, xb, y1, pk, aspect, TRI2D_ADD);
        tri(x_out, y0, z, xb, y1, pk, x_out, y1, z, aspect, TRI2D_ADD);
        tri(xb, y0, pk, x_in, y0, z, x_in, y1, z, aspect, TRI2D_ADD);
        tri(xb, y0, pk, x_in, y1, z, xb, y1, pk, aspect, TRI2D_ADD);
    }
    (void)sy1; (void)sy2; (void)sy0;
}

// The jump's effects at screen head position (hx, hy), results ticks since the jump `into`.
static void draw_fx(f32 hx, f32 hy, f32 aspect, f32 Hscr, u32 into, f32 flash_unused)
{
    (void)flash_unused;
    if (!P.white) return;
    const f32 fx = (f32)into / (f32)MV_FX_TICKS;
    const u32 seed = V.seed ^ V.match * 0x9E3779B1u;
    // rays: a fan of narrow triangles from the head, turning, red / green / yellow alternately, fading
    if (into < MV_FX_TICKS) {
        const f32 a = powf(1.0F - fx, 1.6F) * 0.85F, rot = 0.011F * (f32)into;
        const f32 len = 3.5F;
        for (int i = 0; i < MV_NRAY; i++) {
            const f32 ang = rot + 6.2831853F * (f32)i / (f32)MV_NRAY, hw = 0.055F + 0.02F * unit(seed, (u32)i, 5u);
            const f32 *col = i % 3 == 0 ? kRed : i % 3 == 1 ? kGreen : kYellow;
            const f32 c0[4] = { col[0] * a, col[1] * a, col[2] * a, a }, c1[4] = { 0, 0, 0, 0 };
            tri(hx, hy, c0, hx + len * cosf(ang - hw), hy + len * sinf(ang - hw), c1, hx + len * cosf(ang + hw), hy + len * sinf(ang + hw), c1, aspect, TRI2D_ADD);
        }
    }
    // the burst of the rain: pictures flung out of the head, falling back
    if (P.npic > 0 && into < 100u) {
        const f32 ts = (f32)into / 60.0F;
        for (int i = 0; i < MV_NBURST; i++) {
            const f32 ang = 6.2831853F * unit(seed, (u32)i, 11u), spd = (0.9F + 2.4F * unit(seed, (u32)i, 12u)) * Hscr;
            const f32 life = 0.9F + 0.8F * unit(seed, (u32)i, 13u);
            if (ts > life) continue;
            const f32 px = hx + spd * cosf(ang) * ts, py = hy + spd * sinf(ang) * ts - 0.5F * 1.5F * ts * ts * Hscr * 2.0F;
            const f32 sz = (0.05F + 0.07F * unit(seed, (u32)i, 14u)) * Hscr, fade = clamp01((life - ts) / 0.3F);
            const s32 pi = (s32)(unit(seed, (u32)i, 15u) * (f32)P.npic) % P.npic;
            const f32 asp = P.pic_aspect[pi], hw = asp >= 1.0F ? sz : sz * asp, hh = asp >= 1.0F ? sz / asp : sz;
            const f32 m[4] = { 1, 1, 1, fade }, z[4] = { 0, 0, 0, 0 };
            quad(P.pic[pi], px, py, hw, hh, (unit(seed, (u32)i, 16u) - 0.5F) * 12.0F * ts + 6.0F * unit(seed, (u32)i, 17u), aspect, m, z, TRI2D_ALPHA);
        }
    }
    // the spinning pictures: a ring of them opening round the head, each turning
    if (P.npic > 0 && into < 96u) {
        const f32 u = (f32)into / 96.0F, open = 1.0F - powf(1.0F - clamp01((f32)into / 22.0F), 3.0F);
        const f32 vis = (1.0F - powf(u, 4.0F));
        for (int i = 0; i < MV_NSPRITE; i++) {
            const f32 ang = 6.2831853F * (f32)i / (f32)MV_NSPRITE + 2.2F * u, r = (0.55F + 0.35F * sinf(3.0F * u + (f32)i)) * Hscr * open;
            const f32 sz = 0.15F * Hscr * (0.6F + 0.5F * open) * (0.8F + 0.4F * unit(seed, (u32)i, 21u));
            const s32 pi = (i + (s32)(seed & 7u)) % P.npic;
            const f32 asp = P.pic_aspect[pi], hw = asp >= 1.0F ? sz : sz * asp, hh = asp >= 1.0F ? sz / asp : sz;
            const f32 m[4] = { 1, 1, 1, vis }, z[4] = { 0, 0, 0, 0 };
            quad(P.pic[pi], hx + r * cosf(ang), hy + r * sinf(ang), hw, hh, 9.0F * u * (i & 1 ? 1.0F : -1.0F) + (f32)i, aspect, m, z, TRI2D_ALPHA);
        }
    }
    // the hit marker, on the head: pops in large, settles, fades
    if (P.hit && into < 70u) {
        const f32 pop = 1.0F + 0.9F * powf(1.0F - clamp01((f32)into / 6.0F), 2.0F), fade = into < 40u ? 1.0F : 1.0F - clamp01((f32)(into - 40u) / 30.0F);
        const f32 sz = 0.36F * Hscr * pop, hw = P.hit_aspect >= 1.0F ? sz : sz * P.hit_aspect, hh = P.hit_aspect >= 1.0F ? sz / P.hit_aspect : sz;
        const f32 m[4] = { 1, 1, 1, fade }, z[4] = { 0, 0, 0, 0 };
        quad(P.hit, hx, hy, hw, hh, 0.0F, aspect, m, z, TRI2D_ALPHA);
    }
    // the flash
    if (into < 10u) {
        const f32 a = 0.95F * (1.0F - (f32)into / 10.0F), m[4] = { a, a, a, a };
        tri(-9.0F, -2.0F, m, 9.0F, -2.0F, m, 0.0F, 6.0F, m, aspect, TRI2D_ADD);
        tri(-9.0F, 2.0F, m, 9.0F, 2.0F, m, 0.0F, -6.0F, m, aspect, TRI2D_ADD);
    }
    (void)kCyan;
}

// ---- the overlay: the name and the strip -----------------------------------------------------------------------------------------------
static u32 face_of(void)
{
    CssLook lk;
    cssview_resolved_look(&lk);
    switch (lk.name_font) {
        case CSS_LOOK_FONT_TITLE: return UI_FACE_TITLE;
        case CSS_LOOK_FONT_ORBITRON: return UI_FACE_ORBITRON;
        default: return UI_FACE_BODY;
    }
}

static void upper(char *d, size_t n, const char *s)
{
    size_t i = 0;
    for (; s[i] && i + 1 < n; i++) d[i] = (char)SDL_toupper((unsigned char)s[i]);
    d[i] = 0;
}

static void overlay(UiDrawList *dl, const FsState *st, u32 t, f32 ux0, f32 uy0, f32 ux1, f32 uy1)
{
    dl->count = 0;
    {   // the safe area: the visible part of the picture inset by a twentieth each way
        const f32 ix = 0.05F * (ux1 - ux0), iy = 0.05F * (uy1 - uy0);
        ux0 += ix, ux1 -= ix, uy0 += iy, uy1 -= iy;
    }
    const f32 cxu = 0.5F * (ux0 + ux1);
    // the name: said half a second after the jump, it comes up big (the select screen's name face, its shadow ring in the paper colour)
    if (V.jump_known && t >= V.jump + MV_NAME_AFTER) {
        char name[160] = "";
        for (s32 i = 0; i < V.nw; i++) {
            char one[48];
            upper(one, sizeof one, V.w[i].label);
            if (i) snprintf(name + strlen(name), sizeof name - strlen(name), " & ");
            snprintf(name + strlen(name), sizeof name - strlen(name), "%s", one);
        }
        const u32 face = face_of();
        const f32 age = (f32)(t - V.jump - MV_NAME_AFTER);
        const f32 in = clamp01(age / 9.0F), over = 1.0F + 0.35F * powf(1.0F - in, 2.0F) * sinf(in * 3.14159F);   // (a pop with an overshoot)
        f32 h = MV_NAME_H * over;
        const f32 maxw = (ux1 - ux0) * 0.86F;
        f32 w = ui_text_w_face(face, name, h);
        if (w > maxw) h *= maxw / w, w = maxw;
        const f32 x = cxu - 0.5F * w, y = uy1 - 0.20F * (uy1 - uy0) - h;
        const u8 a = (u8)(255.0F * in);
        const f32 o = fmaxf(0.5F, 0.045F * h);
        static const s8 kRing[8][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 }, { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
        for (int i = 0; i < 8; i++) uidl_text_face(dl, face, x + (f32)kRing[i][0] * o + 0.04F * h, y + (f32)kRing[i][1] * o + 0.06F * h, h, ui_rgba(10, 8, 24, (u8)(a * 0.85F)), name);
        uidl_text_face(dl, face, x, y, h, ui_rgba(255, 255, 255, a), name);
    }
    // the strip: each player's place, name, stocks left, KOs and falls
    const MatchStats *m = &st->stats;
    s32 order[SESSION_MAX_PLAYERS], n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (st->desc.slot[p].active) order[n++] = p;
    for (s32 i = 1; i < n; i++)
        for (s32 j = i; j > 0 && m->place[order[j]] < m->place[order[j - 1]]; j--) {
            const s32 tmp = order[j];
            order[j] = order[j - 1], order[j - 1] = tmp;
        }
    if (n > 0) {
        const f32 sh = 17.0F, sy = uy1 - sh, sx = ux0, sw = ux1 - ux0;
        uidl_rect(dl, sx, sy, sw, sh, ui_rgba(8, 8, 18, 175));
        const f32 cw = sw / (f32)n;
        for (s32 i = 0; i < n; i++) {
            const s32 p = order[i];
            const bool win = m->place[p] == 0;
            const u32 pc = ui_player_color(p), ink = win ? ui_rgba(255, 235, 110, 255) : ui_rgba(225, 225, 240, 255);
            const f32 x = sx + cw * (f32)i + 2.0F;
            static const char *const kPlace[8] = { "1ST", "2ND", "3RD", "4TH", "5TH", "6TH", "7TH", "8TH" };
            const char *pl = m->place[p] < 8 ? kPlace[m->place[p]] : "-";
            char who[96], num[96];
            const char *label = V.s && V.s->content ? session_slot_label(V.s->content, &st->desc.slot[p]) : "?";
            snprintf(who, sizeof who, "%s  P%d%s  %s", pl, (int)p + 1, mslot_cpu(&st->desc.slot[p]) ? " CPU" : "", label);
            const s32 stocks0 = st->desc.stocks ? st->desc.stocks : FSESSION_STOCKS;
            const s32 left = stocks0 - (s32)m->falls[p] > 0 ? stocks0 - (s32)m->falls[p] : 0;
            snprintf(num, sizeof num, "STOCKS %d   KOS %d   FALLS %d", (int)left, (int)m->kos[p], (int)m->falls[p]);
            uidl_rect(dl, x - 1.0F, sy + 1.5F, 0.9F, sh - 3.0F, pc);
            f32 th = 5.2F;
            const f32 avail = cw - 6.0F;
            if (uidl_text_w(who, th) > avail) th *= avail / uidl_text_w(who, th);
            uidl_text(dl, x + 1.5F, sy + 2.2F, th, ink, who);
            f32 th2 = 4.2F;
            if (uidl_text_w(num, th2) > avail) th2 *= avail / uidl_text_w(num, th2);
            uidl_text(dl, x + 1.5F, sy + 10.0F, th2, ui_rgba(190, 195, 215, 255), num);
        }
    }
    if (t >= RESULTS_GENERIC_START_TICK && (t / 20u) % 2u == 0u) {   // above the strip's right end, under the name: nothing else is there
        const char *ps = "PRESS START";
        const f32 ph = 5.0F;
        uidl_text_face(dl, UI_FACE_SUB, ux1 - ui_text_w_face(UI_FACE_SUB, ps, ph), uy1 - 17.0F - ph - 2.0F, ph, ui_rgba(255, 255, 255, 235), ps);   // (the UI's subheading face)
    }
}

// ---- the frame --------------------------------------------------------------------------------------------------------------------------
bool mlgvictor_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)xform;
    if (!c || c->arg[1] != MV_MAGIC || !V.on || !V.s || !V.m || fb_w == 0 || fb_h == 0) return false;
    const FSession *s = V.s;
    const u32 t = c->arg[0];
    const f32 aspect = (f32)fb_w / (f32)fb_h;
    // The mesh layer's state a match's last draw leaves: with the stage hidden (the silhouette theme) the fighter pass ends with mesh_set_suppress(true), and
    // every mesh_draw, mesh_clear_color and mesh_image_draw after it draws nothing (the winner was missing, a frame was torn: only the first frame of a run
    // drew them). Put back, with the other per-draw state of the fighters' draws.
    mesh_set_suppress(false), mesh_set_depth_behind(false), mesh_set_overlay(NULL), mesh_set_draw_skip(NULL, NULL, 0), mesh_set_recolor(NULL, 0);
    mesh_set_capture_tag(0), mesh_viewport_mask(NULL, 0);
    mesh_viewport(0, 0, (s32)fb_w, (s32)fb_h, true);
    // the theme's background
    const SessionTheme *sst = party_theme(&s->st, s->content);
    themeview_backdrop(NULL, sst, (f64)t / 60.0, fb_w, fb_h);   // (a coded backdrop, or the theme's picture: themeview.h)
    if (!V.ready) {
        mesh_viewport_reset(fb_w, fb_h);
        return true;
    }
    // the group
    f32 Hg = 0.0F, reach = 0.0F, cx = 0.0F;
    for (s32 i = 0; i < V.nw; i++) cx += V.w[i].x / (f32)V.nw, reach = fmaxf(reach, V.w[i].radius * V.w[i].k * (V.w[i].spec.nbody ? 2.0F : 1.0F));
    const f32 groupw = V.nw > 1 ? (V.w[V.nw - 1].x - V.w[0].x) + 2.0F * reach : 2.0F * reach;
    for (s32 i = 0; i < V.nw; i++) seq_to(&V.w[i], s, t);
    Hg = V.top_s;
    const Cam cam = camera_at(t, aspect, Hg, cx, groupw);
    f32 view[16], proj[16], vp[16], vp2[16];
    camera_persp_matrices(&cam.cp, aspect, V.sc, view, proj, vp);
    mesh_mat_mul(vp2, proj, view);
    // the silhouette of the set stage
    if (V.sim || V.stage_ok) {
        const World *wd = V.sim ? &V.sim->world : &s->sim.world;
        stagemod_silhouette_draw(wd, NULL, V.sc, vp, (Vec2){ 0, 0 }, (Vec2){ 1, 1 });
    }
    draw_rims(vp2, aspect, Hg, cx, groupw, t);
    // the winners: the select screen's sequence at this tick
    const f32 blink = (f32)t;
    for (s32 i = 0; i < V.nw; i++) {
        Win *w = &V.w[i];
        f32 mm[16] = { w->k, 0, 0, 0, 0, w->k, 0, 0, 0, 0, w->k, 0, w->x, V.fy, 0, 1 }, mv[16];
        mesh_mat_mul(mv, view, mm);
        suitdraw_glasses_carry(true);
        models_victor_draw(V.m, w->game, w->kind, w->costume, w->themed, w->in_taunt ? &w->tspec : &w->spec, &w->q, mv, proj, blink, w->port, w->port, t);
        suitdraw_glasses_carry(false);
    }
    // the jump's effects, on the head
    if (t >= V.jump) {
        f32 hx, hy;
        if (project(vp2, cam.head, aspect, &hx, &hy)) {
            draw_fx(hx, hy, aspect, 0.8F, t - V.jump, 0.0F);   // (sizes in half screen heights: the close shot's head is about that big)
        }
    }
    mesh_viewport_reset(fb_w, fb_h);
    // the name and the strip
    static UiDrawList dl;
    f32 ux0, uy0, ux1, uy1;
    ui_render_visible(fb_w, fb_h, &ux0, &uy0, &ux1, &uy1);
    overlay(&dl, &s->st, t, ux0, uy0, ux1, uy1);
    ui_render_draw(&dl, fb_w, fb_h);
    return true;
}

bool mlgvictor_ready(const FSession *s) { return V.on && V.ready && s && V.match == s->st.match_count; }

void mlgvictor_shutdown(void)
{
    forget_match();
    mesh_image_destroy(P.white);
    for (s32 i = 0; i < P.npic; i++) mesh_image_destroy(P.pic[i]);
    mesh_image_destroy(P.hit);
    memset(&P, 0, sizeof P);
}
