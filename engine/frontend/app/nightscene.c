// nightscene.c — see nightscene.h.
#include "nightbeat.h"
#include "nightscene.h"
#include "nightrec.h"
#include "nightvar.h"
#include "strandfn.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "mesh.h"
#include "nightpic.h"
#include "nightpool.h"
#include "rm_png.h"
#include "sm_assets.h"
#include "sm_player.h"
#include "stb_image.h"
#include "ui/results_pool.h"
#include "ui/vtrans.h"
#include "killframe.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define NS_W 960u    // the scene's targets (4:3, as every night screen)
#define NS_H 720u
#define NS_WIDE_MIN 960u    // the wire look's targets: NS_H tall, as wide as the window's shape (between 4:3 and 21:9)
#define NS_WIDE_MAX 1728u
#define NS_FADE 8u   // results ticks: a scene fades in from black and out to it
#define NS_SLOW_PRE 8u    // the slow motion starts this many World ticks before the hit...
#define NS_SLOW_POST 24u  // ...and ends this many after
#define NS_CAM_SMOOTH 14  // the camera's path: the tracked centre averaged over this many ticks each side

static NsConfig s_cfg;
static bool s_cfg_init;

void nightscene_defaults(NsConfig *c)
{
    memset(c, 0, sizeof *c);
    c->lead = 100, c->tail = 50, c->slowmo = 0.35F;
    c->track = NS_TRACK_ATTACKER, c->yaw = 45.0F, c->tilt = -12.0F, c->dist = 56.0F, c->fovy = 40.0F, c->vary = true;
    c->proj = true, c->shape = NS_SHAPE_SQUARE, c->count = 3, c->spread = 120.0F, c->elev = 35.0F, c->pdist = 2.5F, c->size = 1.0F;
    c->mat_mask = 1u << NS_MAT_CHROME;   // the user's lean: a generic shiny/metallic stage (BUMP stays selectable)
    c->chrome_tint[0] = 0.92F, c->chrome_tint[1] = 0.95F, c->chrome_tint[2] = 1.0F, c->chrome_rough = 0.12F, c->chrome_warp = 1.0F, c->chrome_env = NS_ENV_STUDIO;
    c->brush_tint[0] = 0.85F, c->brush_tint[1] = 0.88F, c->brush_tint[2] = 0.95F, c->brush_rough = 0.45F, c->brush_angle = 0.0F, c->brush_env = 0.6F, c->brush_env_src = NS_ENV_STUDIO;
    c->mat = NS_MAT_BUMP, c->plane_depth = 2.5F, c->plane_margin = 0.1F, c->bump_scale = 1.0F, c->behind = true;
    c->soft = NS_SOFT_FEATHER, c->soft_r = 10.0F;
    c->strength = 1.0F, c->blend = NS_BLEND_ALBEDO, c->shade = 0.5F, c->facing = 8.0F, c->falloff = 0.3F, c->reach = 2.5F, c->tile = false;
}

const char *const kNsMatNames[NS_MATS] = { "bump", "proj", "chrome", "brushed", "gold", "iridescent", "glass", "toon", "hologram" };

s32 nightscene_pick_mat(const FSession *s)
{
    const char *e = getenv("SM_NS_MAT");
    if (e)
        for (s32 i = 0; i < NS_MATS; i++)
            if (!strcmp(e, kNsMatNames[i])) return i;
    u32 m = s_cfg.mat_mask & ((1u << NS_MATS) - 1u);
    if (!m) return NS_MAT_BUMP;
    s32 n = 0;
    for (s32 i = 0; i < NS_MATS; i++) n += (m >> i) & 1u;
    u32 x = s->st.seed * 2654435761u ^ (s->st.match_count + 1u) * 0x9E3779B1u;   // (a mix of what the match synced: the same on every machine)
    x ^= x >> 15, x *= 0x2C1B3C6Du, x ^= x >> 12;
    s32 k = (s32)(x % (u32)n);
    for (s32 i = 0; i < NS_MATS; i++)
        if ((m >> i) & 1u && k-- == 0) return i;
    return NS_MAT_BUMP;
}

NsConfig *nightscene_config(void)
{
    if (!s_cfg_init) nightscene_defaults(&s_cfg), s_cfg_init = true;
    return &s_cfg;
}

// --- the recording ------------------------------------------------------------------------------------------------------

typedef struct Rec {
    NsWindow w;
    u32 len;                     // w.end - w.start
    u8 *snap;                    // the Sim's state at w.start (sim_save)
    s32 cap;                     // its entity cap
    const MatchAssets *as;       // the match's assets it ran on
    SmPad (*pads)[SESSION_MAX_PLAYERS];
    u8 *lap;                     // World.rules.lap before each step
    f32 (*pos)[2][3];            // the attacker's and the victim's body centres before each step (the stage's units)
    u8 *pv;                      // which of them were there (bit 0 attacker, 1 victim)
    u32 n;                       // steps kept
    bool recording, whole;
} Rec;

static struct {
    Rec r[NS_MAX_SCENES];
    s32 n;
    s32 src;       // NS_SRC_*: whose windows these are (the scenes' or the near-miss variation's)
    f32 slowmo;    // its own slow motion (0: the config's)
} R;

static f32 slowmo_now(void)
{
    const f32 s = R.slowmo > 0.0F ? R.slowmo : s_cfg.slowmo;
    return s > 0.05F ? s : 0.05F;
}

static void rec_free(Rec *r)
{
    free(r->snap), free(r->pads), free(r->lap), free(r->pos), free(r->pv);
    memset(r, 0, sizeof *r);
}

// A body's centre (its collision diamond's middle) in the stage's units; false: no body, or past the blast lines (KO'd).
static bool body_centre(const World *w, s32 port, f32 out[3])
{
    if (nightrec_is_enemy(port)) return nightrec_enemy_body(w, port, out);   // (a Subspace enemy's hit: nightrec_hits_all)
    if (port < 0 || port >= SESSION_MAX_PLAYERS) return false;
    const Entity *e = player_active_c(w, port);
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !as->stage_game) return false;
    const f32 kst = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    const f32 k = sm_game_scale(as, e->game, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    out[0] = e->posture.pos.x * k, out[1] = (e->posture.pos.y + 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom)) * k, out[2] = e->posture.pos.z * k;
    const StageRect *b = &as->stage.blast;
    return b->right > b->left ? out[0] > b->left && out[0] < b->right && out[1] > b->bottom && out[1] < b->top : true;
}

void nightscene_tap(const FSession *s, const Sim *sim, const SmPad *pads, s32 n)
{
    (void)s;
    const u32 t = sim->world.tick;
    for (s32 i = 0; i < R.n; i++) {
        Rec *r = &R.r[i];
        if (t == r->w.start) {   // the scene's first step: the state it starts from (again, on a replay: the same bytes)
            const size_t sz = sim_state_size(sim);
            u8 *b = realloc(r->snap, sz);
            if (!b) continue;
            r->snap = b, sim_save(sim, r->snap);
            r->cap = sim->entity_cap, r->as = sim->assets, r->n = 0, r->recording = true, r->whole = false;
        }
        if (!r->recording) continue;
        if (t != r->w.start + r->n) {   // (a jump: a replay started over before the end; it records again from the start)
            r->recording = false;
            continue;
        }
        const u32 k = r->n;
        memset(r->pads[k], 0, sizeof r->pads[k]);
        memcpy(r->pads[k], pads, sizeof(SmPad) * (size_t)(n < SESSION_MAX_PLAYERS ? n : SESSION_MAX_PLAYERS));
        r->lap[k] = sim->world.rules.lap;
        r->pv[k] = (u8)((body_centre(&sim->world, r->w.attacker, r->pos[k][0]) ? 1 : 0) | (body_centre(&sim->world, r->w.victim, r->pos[k][1]) ? 2 : 0));
        if (++r->n >= r->len) {
            r->recording = false, r->whole = true;
            SDL_Log("nightscene: scene %d kept (P%d on P%d, World ticks %u..%u, the hit at %u)", (int)i + 1, r->w.attacker + 1, r->w.victim + 1, r->w.start,
                    r->w.end, r->w.hit);
        }
    }
}

void nightscene_plan(const NsWindow *w, s32 n) { nightscene_plan_src(w, n, NS_SRC_SCENES, 0.0F); }

s32 nightscene_source(void) { return R.src; }

void nightscene_plan_src(const NsWindow *w, s32 n, s32 src, f32 slowmo)
{
    nightscene_config();   // (the defaults, if nothing chose scenes before: windows from elsewhere skip nightscene_choose)
    R.src = src, R.slowmo = slowmo;
    for (s32 i = 0; i < NS_MAX_SCENES; i++) rec_free(&R.r[i]);
    R.n = 0;
    for (s32 i = 0; i < n && R.n < NS_MAX_SCENES; i++) {
        if (w[i].end <= w[i].start) continue;
        Rec *r = &R.r[R.n];
        r->w = w[i], r->len = w[i].end - w[i].start;
        r->pads = calloc(r->len, sizeof *r->pads), r->lap = calloc(r->len, 1), r->pos = calloc(r->len, sizeof *r->pos), r->pv = calloc(r->len, 1);
        if (!r->pads || !r->lap || !r->pos || !r->pv) {
            rec_free(r);
            continue;
        }
        R.n++;
    }
}

s32 nightscene_planned(void) { return R.n; }
bool nightscene_window(s32 i, NsWindow *out) { return i >= 0 && i < R.n ? (*out = R.r[i].w, true) : false; }

bool nightscene_take(s32 i, const void *snap, u32 snap_tick, s32 cap, const MatchAssets *as, const SmPad (*pads)[SESSION_MAX_PLAYERS], const u8 *lap,
                     const f32 (*pct)[SESSION_MAX_PLAYERS], u32 log_t0, u32 log_n)
{
    if (i < 0 || i >= R.n || !snap || !as) return false;
    Rec *r = &R.r[i];
    if (snap_tick > r->w.start || snap_tick < log_t0 || r->w.end > log_t0 + log_n) return false;
    Sim *sim = calloc(1, sizeof *sim);
    if (!sim) return false;
    sim_init(sim, as, 0, cap);
    sim_load(sim, snap);
    for (u32 t = snap_tick; t < r->w.start; t++) {   // (to the window's start)
        SmPad p[SESSION_MAX_PLAYERS];
        memcpy(p, pads[t - log_t0], sizeof p);
        sim->world.rules.lap = lap[t - log_t0];
        sim_step_pads(sim, p, SESSION_MAX_PLAYERS);
    }
    const size_t sz = sim_state_size(sim);
    u8 *b = realloc(r->snap, sz);
    if (!b) return free(sim), false;
    r->snap = b, sim_save(sim, r->snap);
    r->cap = cap, r->as = as, r->n = 0, r->recording = false, r->whole = false;
    for (u32 k = 0; k < r->len; k++) {   // (through it: what the tap would have kept)
        const u32 t = r->w.start + k;
        memcpy(r->pads[k], pads[t - log_t0], sizeof r->pads[k]);
        r->lap[k] = lap[t - log_t0];
        r->pv[k] = (u8)((body_centre(&sim->world, r->w.attacker, r->pos[k][0]) ? 1 : 0) | (body_centre(&sim->world, r->w.victim, r->pos[k][1]) ? 2 : 0));
        SmPad p[SESSION_MAX_PLAYERS];
        memcpy(p, r->pads[k], sizeof p);
        sim->world.rules.lap = r->lap[k];
        sim_step_pads(sim, p, SESSION_MAX_PLAYERS);
    }
    r->n = r->len, r->whole = true;
    s32 off = 0;   // (the check: every fighter's percent at the window's end as the match had it; a mismatch: the log's replay diverged)
    if (pct && r->w.end < log_t0 + log_n)
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
            const Entity *e = player_active_c(&sim->world, p);
            if ((e ? e->fighter.percent : 0.0F) != pct[r->w.end - log_t0][p]) off++;
        }
    free(sim);
    SDL_Log("nightscene: scene %d taken from the match log (P%d on P%d, World ticks %u..%u, %u ticks stepped)%s", (int)i + 1, r->w.attacker + 1,
            r->w.victim + 1, r->w.start, r->w.end, r->w.end - snap_tick, !pct ? "" : off ? ": DIVERGED from the match (percents differ)" : ", the match's percents at its end");
    return true;
}

#define NS_SC_BEFORE 90u
#define NS_SC_AFTER 30u
s32 nightscene_choose(const NsHit *H, u32 nh, u32 w0, u32 decided, NsWindow *out)
{
    const NsConfig *nc = nightscene_config();
    const u32 apart = (u32)((nc->lead + nc->tail) * 3 / 4);
    f32 *score = nh ? malloc(nh * sizeof *score) : NULL;
    if (nh && !score) return 0;
    s32 last_ko = -1;
    for (u32 i = 0; i < nh; i++) {
        const u32 ti = kf_moment_tick(H[i].before, KF_MOMENT_IMPACT);
        f32 sc = 0.0F;
        s32 cnt = 0;
        u8 who = 0;
        for (u32 j = 0; j < nh; j++) {
            const u32 tj = kf_moment_tick(H[j].before, KF_MOMENT_IMPACT);
            if (tj + NS_SC_BEFORE < ti || tj > ti + NS_SC_AFTER) continue;
            sc += H[j].dmg + (H[j].kill && j != i ? 15.0F : 0.0F);
            cnt++, who |= (u8)(1u << (H[j].a & 7u));
        }
        sc += 4.0F * (f32)(cnt - 1) + ((who & (who - 1)) ? 8.0F : 0.0F) + (H[i].kill ? 35.0F : 0.0F);
        score[i] = ti > w0 + 10u ? sc : -1.0F;
        if (H[i].kill && (last_ko < 0 || H[i].before > H[last_ko].before)) last_ko = (s32)i;
    }
    s32 pick[NS_MAX_SCENES], np = 0;
    f32 got[NS_MAX_SCENES];
    if (last_ko >= 0 && score[last_ko] >= 0.0F) got[np] = score[last_ko], pick[np++] = last_ko;
    else last_ko = -1;
    while (np < NS_MAX_SCENES) {
        s32 best = -1;
        f32 bs = 0.0F;
        for (u32 i = 0; i < nh; i++) {
            if (score[i] < 0.0F) continue;
            const u32 ti = kf_moment_tick(H[i].before, KF_MOMENT_IMPACT);
            bool near = false;
            f32 sc = score[i];
            for (s32 q = 0; q < np; q++) {
                const u32 tq = kf_moment_tick(H[pick[q]].before, KF_MOMENT_IMPACT);
                near |= (ti > tq ? ti - tq : tq - ti) < apart;
                if (H[pick[q]].a == H[i].a) sc *= 0.75F;
            }
            if (!near && (best < 0 || sc > bs)) best = (s32)i, bs = sc;
        }
        if (best < 0) break;
        got[np] = bs, pick[np++] = best;
    }
    free(score);
    for (s32 x = 1; x < np; x++)   // the match's order, the deciding KO last
        for (s32 y = x; y > 0 && (pick[y - 1] == last_ko || (pick[y] != last_ko && H[pick[y]].before < H[pick[y - 1]].before)); y--) {
            const s32 t = pick[y];
            const f32 g = got[y];
            pick[y] = pick[y - 1], got[y] = got[y - 1], pick[y - 1] = t, got[y - 1] = g;
        }
    s32 n = 0;
    for (s32 q = 0; q < np; q++) {
        const NsHit *h = &H[pick[q]];
        const u32 hit = kf_moment_tick(h->before, KF_MOMENT_IMPACT);
        u32 start = hit > (u32)nc->lead ? hit - (u32)nc->lead : 0u, end = hit + (u32)nc->tail;
        if (start <= w0) start = w0 + 1u;
        if (decided && end > decided + VT_LAP_END - 2u) end = decided + VT_LAP_END - 2u;   // (the victory lap is the last the sim steps with pads)
        if (end <= start + 10u) continue;
        out[n++] = (NsWindow){ start, hit, end, h->before, h->a, h->v, h->kill };
        SDL_Log("nightscene: scene %d: P%d on P%d at %u%s, score %.0f", (int)n, h->a + 1, h->v + 1, hit, h->kill ? " (a KO)" : "", (double)got[q]);
    }
    return n;
}

s32 nightscene_ready(void)
{
    s32 k = 0;
    for (s32 i = 0; i < R.n; i++) k += R.r[i].whole;
    return k;
}

bool nightscene_active(const FSession *s)
{
    return s && s->st.phase == SESSION_RESULTS && session_night(&s->st) && nightscene_ready() > 0 && (R.src == NS_SRC_NEARMISS ? nightvar_pick(s) == NV_NEARMISS : nightvar_scenes_like(nightvar_pick(s)));
}

// --- the timeline -------------------------------------------------------------------------------------------------------

// A scene's slow stretch (local ticks a..b, from its start) and its length in results ticks.
static void slow_span(const Rec *r, f32 sm, f32 *a, f32 *b, f32 *len)
{
    const s32 h = (s32)r->w.hit - (s32)r->w.start;
    s32 x = h - (s32)NS_SLOW_PRE, y = h + (s32)NS_SLOW_POST;
    if (x < 0) x = 0;
    if (y > (s32)r->n) y = (s32)r->n;
    if (y < x) y = x;
    *a = (f32)x, *b = (f32)y;
    *len = *a + (*b - *a) / sm + ((f32)r->n - *b);
}

// The scene tick (local, fractional) results tick u of the scene shows.
static f32 remap(const Rec *r, f32 sm, f32 u)
{
    f32 a, b, len;
    slow_span(r, sm, &a, &b, &len);
    const f32 sa = (b - a) / sm;
    if (u < a) return u;
    if (u < a + sa) return a + (u - a) * sm;
    return b + (u - a - sa);
}

// What the results tick t shows: a scene (an index into R.r) and its results tick u and length. False: none.
static bool scene_at(u32 t, s32 *scene, f32 *u, f32 *len)
{
    const f32 sm = slowmo_now();
    s32 list[NS_MAX_SCENES], n = 0;
    for (s32 i = 0; i < R.n; i++)
        if (R.r[i].whole) list[n++] = i;
    if (!n) return false;
    if (results_night_t(1u) == 0) list[0] = list[n - 1], n = 1;   // ONE SCENE (results_night_single): the deciding KO's (the last), again and again
    f32 total = 0, L[NS_MAX_SCENES];
    for (s32 k = 0; k < n; k++) {
        f32 a, b;
        slow_span(&R.r[list[k]], sm, &a, &b, &L[k]);
        total += L[k];
    }
    if (total <= 0.0F) return false;
    f32 x = fmodf(nightbeat_warp(NB_KEY_SCENES, (f32)t, L, n), total);   // (the scenes' cuts on the jingle's cue beats: nightbeat.h)
    for (s32 k = 0; k < n; k++) {
        if (x < L[k] || k == n - 1) {
            *scene = list[k], *u = x < L[k] ? x : L[k], *len = L[k];
            return true;
        }
        x -= L[k];
    }
    return false;
}

// --- the scene's Sim ----------------------------------------------------------------------------------------------------

static struct {
    Sim *cur, *prv;
    s32 scene;      // the Rec cur is from (-1 none)
    u32 at;         // cur's World is the scene's at local tick `at` (steps taken)
    s32 prv_at;     // prv's (-1: none)
} P = { NULL, NULL, -1, 0, -1 };

// cur at local tick `want` (prv at want - 1 when it can be). False: the scene can't run (its assets went).
static bool seek(const FSession *s, s32 scene, u32 want)
{
    const Rec *r = &R.r[scene];
    if (!r->snap || r->as != fsession_match_assets(s) || !r->as) return false;
    if (!P.cur) P.cur = calloc(1, sizeof(Sim)), P.prv = calloc(1, sizeof(Sim));
    if (!P.cur || !P.prv) return false;
    if (want > r->n) want = r->n;
    if (P.scene != scene || P.at > want) {
        sim_init(P.cur, r->as, 0, r->cap);
        sim_load(P.cur, r->snap);
        P.scene = scene, P.at = 0, P.prv_at = -1;
    }
    while (P.at < want) {
        if (P.at + 1u == want) memcpy(P.prv, P.cur, sizeof(Sim)), P.prv_at = (s32)P.at;
        SmPad pads[SESSION_MAX_PLAYERS];
        memcpy(pads, r->pads[P.at], sizeof pads);
        P.cur->world.rules.lap = r->lap[P.at];
        sim_step_pads(P.cur, pads, SESSION_MAX_PLAYERS);
        P.at++;
    }
    return true;
}

// The camera's point at local tick T: the tracked centre (the attacker's, the victim's or between them) averaged over the ticks around.
// *spread: how far apart the two are (BOTH widens the shot by it).
static bool cam_point(const Rec *r, f32 T, s32 track, f32 out[3], f32 *spread)
{
    f32 sum[3] = { 0, 0, 0 }, wsum = 0, sp = 0;
    const s32 c = (s32)floorf(T);
    for (s32 k = c - NS_CAM_SMOOTH; k <= c + NS_CAM_SMOOTH; k++) {
        const s32 i = k < 0 ? 0 : k >= (s32)r->n ? (s32)r->n - 1 : k;
        if (i < 0) continue;
        const f32 wt = (f32)(NS_CAM_SMOOTH + 1) - fabsf((f32)k - T);
        if (wt <= 0.0F) continue;
        const u8 v = r->pv[i];
        f32 p[3];
        if (track == NS_TRACK_BOTH && (v & 3) == 3) {
            for (int a = 0; a < 3; a++) p[a] = 0.5F * (r->pos[i][0][a] + r->pos[i][1][a]);
            const f32 dx = r->pos[i][0][0] - r->pos[i][1][0], dy = r->pos[i][0][1] - r->pos[i][1][1];
            sp += wt * sqrtf(dx * dx + dy * dy);
        } else {
            const s32 who = track == NS_TRACK_VICTIM ? 1 : 0;
            const s32 pick = v & (1 << who) ? who : v & (1 << (1 - who)) ? 1 - who : -1;
            if (pick < 0) continue;
            memcpy(p, r->pos[i][pick], sizeof p);
        }
        for (int a = 0; a < 3; a++) sum[a] += wt * p[a];
        wsum += wt;
    }
    if (wsum <= 0.0F) return false;
    for (int a = 0; a < 3; a++) out[a] = sum[a] / wsum;
    *spread = sp / wsum;
    return true;
}

// The scene's camera at local tick T (the stage's units): the tracked point, turned and tilted. *dist_out: its distance.
// The per-scene cameras (NsConfig.vary; the cutout's presets, nightcutout.c): yaw and tilt (degrees, NsConfig's sense), the distance's
// factor, whom it follows (-1: the config's NS_TRACK_*), the field of view's factor. Preset 0 is the config's own camera.
typedef struct ScPreset { f32 yaw, tilt, zoom; s32 track; f32 fov; const char *name; } ScPreset;
static const ScPreset kScPreset[] = {
    { 0.0F, 0.0F, 1.0F, -1, 1.0F, "the studio's" },
    { 22.0F, 16.0F, 0.80F, NS_TRACK_ATTACKER, 1.0F, "low hero" },
    { -28.0F, -28.0F, 1.10F, NS_TRACK_BOTH, 1.0F, "high" },
    { 38.0F, -6.0F, 1.30F, NS_TRACK_BOTH, 1.15F, "wide" },
    { -15.0F, 8.0F, 0.65F, NS_TRACK_VICTIM, 1.0F, "close on the victim" },
    { 0.0F, -4.0F, 1.0F, NS_TRACK_BOTH, 1.0F, "side on" },
    { 12.0F, 26.0F, 0.90F, NS_TRACK_ATTACKER, 1.1F, "worm's eye" },
};
#define NSC_PRESETS ((s32)(sizeof kScPreset / sizeof kScPreset[0]))
static u32 s_cam_seed;
static f32 s_cur_fovy = 40.0F;   // the scene on show's field of view (the composite's rays)   // the session's seed and match (set each frame by nightscene_pre_frame): the presets' pick
static u32 sc_mix(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static s32 sc_preset_for(s32 i)
{
    if (!s_cfg.vary || i < 0) return 0;
    s32 p = (s32)(sc_mix(s_cam_seed * 0x9E3779B1u ^ sc_mix((u32)i * 0x27D4EB2Fu + 23u)) % (u32)NSC_PRESETS);
    if (i > 0 && p == sc_preset_for(i - 1)) p = (p + 1) % NSC_PRESETS;
    return p;
}

static void scene_camera(const Rec *r, f32 T, f32 kst, CameraPersp *cam, f32 *dist_out)
{
    const s32 idx = r >= R.r && r < R.r + NS_MAX_SCENES ? (s32)(r - R.r) : -1;
    const ScPreset *pr = &kScPreset[sc_preset_for(idx)];
    const bool own = pr == &kScPreset[0];
    const s32 track = pr->track >= 0 ? pr->track : s_cfg.track;
    // (a preset's yaw mirrored by the scene's own coin: the left or the right of the fighters)
    const f32 sgn = idx >= 0 && (sc_mix(s_cam_seed ^ (u32)idx * 977u + 5u) & 1u) ? -1.0F : 1.0F;
    f32 tp[3], spread = 0;
    if (!cam_point(r, T, track, tp, &spread)) tp[0] = tp[1] = tp[2] = 0.0F;
    const f32 d2r = 0.017453292519943295F, yaw = (own ? s_cfg.yaw : pr->yaw * sgn) * d2r, el = -(own ? s_cfg.tilt : pr->tilt) * d2r;
    const f32 dist = (s_cfg.dist * pr->zoom + (track == NS_TRACK_BOTH ? 0.9F * spread * kst : 0.0F)) / (kst > 0.0F ? kst : 1.0F);
    cam->at = (Vec3){ tp[0], tp[1], tp[2] };
    cam->eye = (Vec3){ tp[0] + dist * sinf(yaw) * cosf(el), tp[1] + dist * sinf(el), tp[2] + dist * cosf(yaw) * cosf(el) };
    // (a low angle never goes under the floor the fighters stand on: about a body's half height below the tracked centre, at most)
    const f32 floor_y = tp[1] - 6.0F / (kst > 0.0F ? kst : 1.0F);
    if (cam->eye.y < floor_y) cam->eye.y = floor_y;
    cam->fovy_deg = s_cfg.fovy * pr->fov;
    if (dist_out) *dist_out = dist;
}

// --- the image plane (NS_MAT_BUMP) ----------------------------------------------------------------------------------------
// Facing the scene's mean view, plane_depth half-widths behind the mean look-at point; sized to hold every frustum of the scene's camera
// (its four corner rays at every other tick met with the plane), plus the margin, then grown to the image's shape (covering).
typedef struct Plane { f32 c[4], r[4], u[4]; } Plane;   // centre; right (w: half width); up (w: half height)

static void v3_norm(f32 v[3]);
static void v3_cross(const f32 a[3], const f32 b[3], f32 o[3]);

static void fit_plane(const Rec *r, f32 kst, f32 hw, f32 aspect, f32 img_aspect, Plane *P0)
{
    f32 F[3] = { 0, 0, 0 }, A[3] = { 0, 0, 0 };
    s32 k = 0;
    for (u32 t = 0; t < r->n; t += 2, k++) {
        CameraPersp c = { 0 };
        scene_camera(r, (f32)t, kst, &c, NULL);
        f32 d[3] = { c.at.x - c.eye.x, c.at.y - c.eye.y, c.at.z - c.eye.z };
        v3_norm(d);
        for (int a = 0; a < 3; a++) F[a] += d[a];
        A[0] += c.at.x, A[1] += c.at.y, A[2] += c.at.z;
    }
    if (!k) k = 1;
    for (int a = 0; a < 3; a++) A[a] /= (f32)k;
    v3_norm(F);
    const f32 up[3] = { 0, 1, 0 }, back[3] = { 0, 0, -1 };
    f32 R[3], U[3];
    v3_cross(F, fabsf(F[1]) > 0.98F ? back : up, R);
    v3_norm(R);
    v3_cross(R, F, U);
    f32 C[3];
    for (int a = 0; a < 3; a++) C[a] = A[a] + F[a] * s_cfg.plane_depth * hw;
    CameraPersp c0 = { 0 };   // (the scene's field of view: its preset's)
    scene_camera(r, 0.0F, kst, &c0, NULL);
    const f32 th = tanf(c0.fovy_deg * 0.5F * 0.017453292519943295F);
    f32 lo[2] = { 1e30F, 1e30F }, hi[2] = { -1e30F, -1e30F };
    for (u32 t = 0; t < r->n; t += 2) {
        CameraPersp c = { 0 };
        scene_camera(r, (f32)t, kst, &c, NULL);
        f32 f[3] = { c.at.x - c.eye.x, c.at.y - c.eye.y, c.at.z - c.eye.z }, cr[3], cu[3];
        v3_norm(f);
        v3_cross(f, fabsf(f[1]) > 0.98F ? back : up, cr);
        v3_norm(cr);
        v3_cross(cr, f, cu);
        for (int q = 0; q < 4; q++) {
            const f32 sx = (q & 1 ? 1.0F : -1.0F) * th * aspect, sy = (q & 2 ? 1.0F : -1.0F) * th;
            const f32 d[3] = { f[0] + cr[0] * sx + cu[0] * sy, f[1] + cr[1] * sx + cu[1] * sy, f[2] + cr[2] * sx + cu[2] * sy };
            const f32 den = d[0] * F[0] + d[1] * F[1] + d[2] * F[2];
            if (den < 0.05F) continue;   // (a ray nearly along the plane: it'd run off to infinity)
            const f32 tt = ((C[0] - c.eye.x) * F[0] + (C[1] - c.eye.y) * F[1] + (C[2] - c.eye.z) * F[2]) / den;
            if (tt <= 0.0F) continue;
            const f32 h[3] = { c.eye.x + d[0] * tt - C[0], c.eye.y + d[1] * tt - C[1], c.eye.z + d[2] * tt - C[2] };
            const f32 x = h[0] * R[0] + h[1] * R[1] + h[2] * R[2], y = h[0] * U[0] + h[1] * U[1] + h[2] * U[2];
            lo[0] = fminf(lo[0], x), lo[1] = fminf(lo[1], y), hi[0] = fmaxf(hi[0], x), hi[1] = fmaxf(hi[1], y);
        }
    }
    if (hi[0] < lo[0]) lo[0] = lo[1] = -hw, hi[0] = hi[1] = hw;
    const f32 cx = 0.5F * (lo[0] + hi[0]), cy = 0.5F * (lo[1] + hi[1]);
    f32 hx = 0.5F * (hi[0] - lo[0]) * (1.0F + s_cfg.plane_margin), hy = 0.5F * (hi[1] - lo[1]) * (1.0F + s_cfg.plane_margin);
    if (hx < 1e-3F) hx = 1e-3F;
    if (hy < 1e-3F) hy = 1e-3F;
    if (hx / hy < img_aspect) hx = hy * img_aspect;
    else hy = hx / img_aspect;
    for (int a = 0; a < 3; a++) P0->c[a] = C[a] + R[a] * cx + U[a] * cy, P0->r[a] = R[a], P0->u[a] = U[a];
    P0->c[3] = 0, P0->r[3] = hx, P0->u[3] = hy;
}

// --- the projectors ---------------------------------------------------------------------------------------------------

typedef struct Proj { f32 p[4], f[4], r[4], u[4]; } Proj;

static void v3_norm(f32 v[3])
{
    const f32 l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6F) v[0] /= l, v[1] /= l, v[2] /= l;
}
static void v3_cross(const f32 a[3], const f32 b[3], f32 o[3]) { o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0]; }

// The projectors around the stage (its middle c, half width hw: the stage's units).
static s32 projectors(const f32 c[3], f32 hw, Proj *out)
{
    const NsConfig *g = &s_cfg;
    const s32 n = g->count < 1 ? 1 : g->count > NS_MAX_PROJ ? NS_MAX_PROJ : g->count;
    const f32 D = g->pdist * hw, d2r = 0.017453292519943295F;
    for (s32 i = 0; i < n; i++) {
        const f32 az = (n == 1 ? 0.0F : g->spread * ((f32)i / (f32)(n - 1) - 0.5F)) * d2r, el = g->elev * d2r;
        const f32 a[3] = { sinf(az) * cosf(el), sinf(el), cosf(az) * cosf(el) };
        Proj *P0 = &out[i];
        memset(P0, 0, sizeof *P0);
        f32 F[3];
        if (g->shape == NS_SHAPE_DOME) {   // the half sphere's centre behind the stage from its shell; its axis toward the shell
            for (int k = 0; k < 3; k++) P0->p[k] = c[k] - a[k] * D * 0.5F, F[k] = a[k];
            P0->p[3] = (g->size < 0.05F ? 0.05F : g->size) * 1.5707963F;
        } else {   // a square or a lens at the spot, looking at the stage's middle
            for (int k = 0; k < 3; k++) P0->p[k] = c[k] + a[k] * D, F[k] = -a[k];
            P0->p[3] = g->shape == NS_SHAPE_LENS ? tanf((g->size < 0.05F ? 0.05F : g->size) * 30.0F * d2r) : (g->size < 0.05F ? 0.05F : g->size) * hw;
        }
        const f32 up[3] = { 0, 1, 0 }, back[3] = { 0, 0, -1 };
        f32 R[3], U[3];
        v3_cross(F, fabsf(F[1]) > 0.98F ? back : up, R);
        v3_norm(R);
        v3_cross(R, F, U);
        memcpy(P0->f, F, sizeof F), memcpy(P0->r, R, sizeof R), memcpy(P0->u, U, sizeof U);
    }
    return n;
}

// --- the wire look (NV_SCENESWIRE) ---------------------------------------------------------------------------------------

// The scenes' clips and camera with the stage and fighters drawn as thin wire over black and a canny-type edge pass on top. The wire is the
// meshes' own triangle edges, posed each frame by the model pass (MESH_CAPTURE_WIRE: barycentric lines in the fragment shader, nothing
// built on the CPU, no stream ring); the edges are found in the composite shader on the normal render (a gaussian blur, Sobel gradients,
// non-maximum suppression, double threshold with one step of hysteresis). Defaults here; per machine $SM_NSW_<NAME>=<value> (dev).
typedef struct NsWire {
    f32 wire_rgb[3], wire_a;     // the wire's colour and strength
    f32 width;                   // the line's width in target pixels (the target is 960x720)
    f32 xray;                    // the share of the lines behind the visible surfaces that still show (0: hidden-line only, 1: all edges alike)
    f32 lo, hi;                  // the edge detector's thresholds (gradient magnitude of the luminance field: low keeps weak edges that touch a strong one)
    f32 blur;                    // the gaussian's tap spacing in target pixels (the blur's radius)
    f32 sil;                     // the fighters' silhouette added to the field (a fighter against a dark backdrop reads as a strong edge)
    f32 edge_rgb[3], edge_a;     // the edges' colour and strength
    f32 glow;                    // the halo round the edges (0: none)
    s32 layers;                  // 0 both, 1 the wire alone, 2 the edges alone (dev: showing each layer)
    // the depth falloff and the layers' weights (2026-12-17: the fighters read first)
    f32 dnear, dfar;             // the falloff's marks: the near one's offset from the fighters' depth and the far one's offset past the stage's back edge, in stage half-widths
    f32 depth_w, depth_a;        // the line width and the strength at the far mark, relative to the near mark
    f32 stage_w, stage_a;        // the stage's lines against the fighters' (1)
    f32 bg_w, bg_a;              // the backdrop's (what lies past the stage)
    f32 stage_rgb[3];            // the stage's and backdrop's wire colour
    f32 edge_bg;                 // the edges not at a fighter against the fighters' (1)
    // the full screen, the framing lines and the reveal (2026-12-18)
    f32 rv_secs, rv_delay;       // the depth reveal's length and its start (seconds from the results screen's start; 0 secs: no reveal)
    f32 rv_dir, rv_band;         // 0 the front sweeps near to far, 1 far to near; the soft band at the front (depth fractions)
    f32 ln_secs;                 // the framing lines draw on over this long (seconds; they start at 0, before the reveal)
    s32 ln_layout;               // 0 vertical (left and right), 1 horizontal (top and bottom), -1 none
    f32 ln_inset;                // how far in from the screen's edges (screen heights; 2026-12-18: vertical lines too, no longer the 4:3 frame's sides)
    f32 ln_bright, ln_hw, ln_am; // the strands' brightness, their half width (screen heights) and waviness
    s32 ln_dir;                  // the draw-on: 0 from the middle out, 1 from the start (top / left) on
    f32 halo, halo_noise, halo_scale, halo_min, halo_out, outer;   // the mask round the lines: width (screen heights), the ragged edge's strength and scale
                                 // (cells per screen height), what is left of the wire at the line, and whether past the line (toward the screen's
                                 // edge) it stays dimmed (1) or comes back (0)
} NsWire;

static f32 envf(const char *n, f32 d)
{
    char k[48];
    snprintf(k, sizeof k, "SM_NSW_%s", n);
    const char *e = getenv(k);
    return e ? (f32)atof(e) : d;
}

static NsWire wire_look(void)
{
    static NsWire w;
    static bool init;
    if (init) return w;
    init = true;
    w = (NsWire){ { 0.30F, 0.55F, 0.95F }, 0.9F, 1.15F, 0.2F, 0.04F, 0.20F, 1.0F, 0.6F, { 0.93F, 0.97F, 1.0F }, 1.0F, 0.35F, 0,
                  -0.12F, 1.2F, 0.7F, 0.6F, 0.8F, 0.8F, 0.6F, 0.5F, { 0.34F, 0.58F, 0.92F }, 0.4F };   // (2026-12-18: the stage was dimmed too far)
    w.wire_rgb[0] = envf("WIRE_R", w.wire_rgb[0]), w.wire_rgb[1] = envf("WIRE_G", w.wire_rgb[1]), w.wire_rgb[2] = envf("WIRE_B", w.wire_rgb[2]);
    w.wire_a = envf("WIRE_A", w.wire_a), w.width = envf("WIDTH", w.width), w.xray = envf("XRAY", w.xray);
    w.lo = envf("LO", w.lo), w.hi = envf("HI", w.hi), w.blur = envf("BLUR", w.blur), w.sil = envf("SIL", w.sil);
    w.edge_rgb[0] = envf("EDGE_R", w.edge_rgb[0]), w.edge_rgb[1] = envf("EDGE_G", w.edge_rgb[1]), w.edge_rgb[2] = envf("EDGE_B", w.edge_rgb[2]);
    w.edge_a = envf("EDGE_A", w.edge_a), w.glow = envf("GLOW", w.glow), w.layers = (s32)envf("LAYERS", 0.0F);
    w.dnear = envf("DEPTH_NEAR", w.dnear), w.dfar = envf("DEPTH_FAR", w.dfar), w.depth_w = envf("DEPTH_W", w.depth_w), w.depth_a = envf("DEPTH_A", w.depth_a);
    w.stage_w = envf("STAGE_W", w.stage_w), w.stage_a = envf("STAGE_A", w.stage_a), w.bg_w = envf("BG_W", w.bg_w), w.bg_a = envf("BG_A", w.bg_a);
    w.stage_rgb[0] = envf("STAGE_R", w.stage_rgb[0]), w.stage_rgb[1] = envf("STAGE_G", w.stage_rgb[1]), w.stage_rgb[2] = envf("STAGE_B", w.stage_rgb[2]);
    w.edge_bg = envf("EDGE_BG", w.edge_bg);
    w.rv_secs = 2.0F, w.rv_delay = 0.3F, w.rv_dir = 0.0F, w.rv_band = 0.22F, w.ln_secs = 1.0F, w.ln_layout = 0, w.ln_inset = 0.08F;
    w.ln_bright = 1.0F, w.ln_hw = 0.046F, w.ln_am = 1.4F, w.ln_dir = 0;
    w.halo = 0.13F, w.halo_noise = 1.2F, w.halo_scale = 26.0F, w.halo_min = 0.04F, w.halo_out = 0.0F, w.outer = 1.0F;
    w.rv_secs = envf("REVEAL_SECS", w.rv_secs), w.rv_delay = envf("REVEAL_DELAY", w.rv_delay), w.rv_dir = envf("REVEAL_DIR", w.rv_dir);
    w.rv_band = envf("REVEAL_BAND", w.rv_band), w.ln_secs = envf("LINE_SECS", w.ln_secs);
    w.ln_layout = (s32)envf("LINES", (f32)w.ln_layout);   // (0 v, 1 h, -1 none)
    w.ln_inset = envf("LINE_INSET", w.ln_layout == 1 ? 0.07F : w.ln_inset), w.ln_bright = envf("LINE_BRIGHT", w.ln_bright);
    w.ln_hw = envf("LINE_WIDTH", w.ln_hw), w.ln_am = envf("LINE_WAVE", w.ln_am), w.ln_dir = (s32)envf("LINE_DIR", (f32)w.ln_dir);
    w.halo = envf("HALO", w.halo), w.halo_noise = envf("HALO_NOISE", w.halo_noise), w.halo_scale = envf("HALO_SCALE", w.halo_scale);
    w.halo_min = envf("HALO_MIN", w.halo_min), w.halo_out = envf("HALO_OUT", w.halo_out);
    w.outer = envf("OUTER", w.outer);   // the side of each line toward the screen's edge goes black behind a ragged noise edge (0: off)
    return w;
}

// --- the drawing --------------------------------------------------------------------------------------------------------

static f32 s_view_aspect = 16.0F / 9.0F;   // the window's shape (nightscene_set_view): the wire look's targets follow it

void nightscene_set_view(u32 w, u32 h)
{
    if (w > 0 && h > 0) s_view_aspect = (f32)w / (f32)h;
}

f32 nightscene_view_aspect(void) { return s_view_aspect; }

static struct {
    MeshTarget *col, *spos, *fpos;
    MeshTarget *wa, *wb;       // the wire look: the triangle edges (hidden-line, and x-ray: MESH_CAPTURE_WIRE / _XRAY), r the coverage
    // (the targets above are this frame's, one of these two sets: the scenes' 4:3 and the wire look's, as wide as the window)
    struct TSet { MeshTarget *col, *spos, *fpos, *wa, *wb; u32 w; } sets[2];
    u32 tw, th;                // this frame's targets' size
    f32 rvq[4];                // the wire look's depth reveal: the near mark's eye depth, 1 / span, the front, the band (signed: the direction)
    f32 ln[8];                 // the framing lines: aspect, brightness, layout, draw-on progress, the two lines' cross positions (screen heights), the clock
    bool wire;                 // this frame is the wire look (NV_SCENESWIRE)
    bool drew;                 // the targets hold this frame's scene
    f32 inv[16], eye[4], ctr[4], fade, near_min;
    Proj pj[NS_MAX_PROJ];
    s32 npj;
    Plane plane;
    f32 img_mean[3];        // the image's mean colour (linear): the rim's tint
    f32 img_aspect;
    MeshImage *img;            // the scene's image (nightpool.h), or the test card
    char img_path[1300];
    MeshImage *card;
    s32 last_scene;
    u32 last_match, last_seed, last_ver;
} D = { .last_scene = -1 };

// A test card for when the pool has no image: a checker with a colour sweep and a frame, so the throw is easy to read.
static MeshImage *test_card(void)
{
    if (D.card) return D.card;
    enum { N = 256 };
    static u8 px[N * N * 4];
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            u8 *p = &px[(y * N + x) * 4];
            const bool chk = ((x / 32) ^ (y / 32)) & 1, edge = x < 6 || y < 6 || x >= N - 6 || y >= N - 6;
            const f32 fx = (f32)x / N, fy = (f32)y / N;
            f32 r = 0.3F + 0.7F * fx, g = 0.3F + 0.7F * (1.0F - fy), b = 0.3F + 0.7F * fy * (1.0F - fx);
            if (chk) r *= 0.45F, g *= 0.45F, b *= 0.45F;
            if (edge) r = g = b = 1.0F;
            p[0] = (u8)(r * 255.0F), p[1] = (u8)(g * 255.0F), p[2] = (u8)(b * 255.0F), p[3] = 255;
        }
    D.card = mesh_image_update(NULL, px, N, N);
    return D.card;
}

// Loaded images, kept until shutdown (an image swapped out mid-show stays alive for the frames still drawing with it)
#define NS_PICS 8
static struct NsPic { char path[1300]; MeshImage *img; f32 aspect, mean[3]; u64 age; } s_pics[NS_PICS];
static u64 s_pic_clock;

static void pick_image(const FSession *s, const Rec *r)
{
    {
        char want[1300] = "";
        if (!nightpool_pick(NIGHT_IMAGE, s->st.seed, s->st.match_count, r->w.key, want, sizeof want)) want[0] = 0;
        if (!strcmp(want, D.img_path) && (D.img || !want[0])) return;
        for (s32 i = 0; i < NS_PICS; i++)
            if (s_pics[i].img && !strcmp(s_pics[i].path, want)) {
                D.img = s_pics[i].img, D.img_aspect = s_pics[i].aspect, memcpy(D.img_mean, s_pics[i].mean, sizeof D.img_mean);
                snprintf(D.img_path, sizeof D.img_path, "%s", want);
                s_pics[i].age = ++s_pic_clock;
                return;
            }
    }
    D.img = NULL;   // (not destroyed: the cache owns it)
    char path[1300] = "";
    if (!nightpool_pick(NIGHT_IMAGE, s->st.seed, s->st.match_count, r->w.key, path, sizeof path)) path[0] = 0;
    D.img_mean[0] = D.img_mean[1] = D.img_mean[2] = 0.2F;
    snprintf(D.img_path, sizeof D.img_path, "%s", path);
    D.img_aspect = 1.0F;
    if (!path[0]) return;
    int w = 0, h = 0, ch = 0;
    u8 *px = stbi_load(path, &w, &h, &ch, 4);
    if (!px) {
        SDL_Log("nightscene: %s: unreadable", path);
        return;
    }
    D.img_aspect = h > 0 ? (f32)w / (f32)h : 1.0F;
    {   // the mean colour (linear), every 7th pixel
        f64 m[3] = { 0, 0, 0 };
        size_t cnt = 0;
        for (size_t i = 0; i < (size_t)w * (size_t)h; i += 7, cnt++)
            for (int c = 0; c < 3; c++) m[c] += pow(px[i * 4 + (size_t)c] / 255.0, 2.2);
        for (int c = 0; c < 3; c++) D.img_mean[c] = cnt ? (f32)(m[c] / (f64)cnt) : 0.2F;
    }
    // at most 1024 on its long side (a box filter): a photo's full size is more than the throw needs, and more than one upload takes
    const int big = w > h ? w : h, f = big > 1024 ? (big + 1023) / 1024 : 1, tw = w / f > 0 ? w / f : 1, th = h / f > 0 ? h / f : 1;
    u8 *sm = f > 1 ? malloc((size_t)tw * (size_t)th * 4) : NULL;
    if (sm) {
        for (int y = 0; y < th; y++)
            for (int x = 0; x < tw; x++) {
                u32 acc[4] = { 0, 0, 0, 0 };
                for (int yy = 0; yy < f; yy++)
                    for (int xx = 0; xx < f; xx++) {
                        const u8 *q = &px[((size_t)(y * f + yy) * (size_t)w + (size_t)(x * f + xx)) * 4];
                        for (int c = 0; c < 4; c++) acc[c] += q[c];
                    }
                for (int c = 0; c < 4; c++) sm[((size_t)y * tw + (size_t)x) * 4 + (size_t)c] = (u8)(acc[c] / (u32)(f * f));
            }
        D.img = mesh_image_update(NULL, sm, (u32)tw, (u32)th);
        free(sm);
    } else {
        D.img = mesh_image_update(NULL, px, (u32)w, (u32)h);
    }
    stbi_image_free(px);
    SDL_Log("nightscene: scene image %s (%dx%d)", path, w, h);
    if (D.img) {   // into the cache: a free slot, else the oldest that isn't on show
        s32 k = -1;
        for (s32 i = 0; i < NS_PICS && k < 0; i++)
            if (!s_pics[i].img) k = i;
        if (k < 0) {
            k = 0;
            for (s32 i = 1; i < NS_PICS; i++)
                if (s_pics[i].age < s_pics[k].age) k = i;
            mesh_image_destroy(s_pics[k].img);   // (8 images back: long out of flight)
        }
        snprintf(s_pics[k].path, sizeof s_pics[k].path, "%s", path);
        s_pics[k].img = D.img, s_pics[k].aspect = D.img_aspect, memcpy(s_pics[k].mean, D.img_mean, sizeof D.img_mean), s_pics[k].age = ++s_pic_clock;
    }
}

static void mat4_inverse_rigid(const f32 m[16], f32 o[16])
{
    // a view matrix (rotation + translation, column-major): its inverse is the transposed rotation and -R^T t
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++) o[c * 4 + r] = m[r * 4 + c];
    o[3] = o[7] = o[11] = 0.0F, o[15] = 1.0F;
    const f32 tx = m[12], ty = m[13], tz = m[14];
    o[12] = -(o[0] * tx + o[4] * ty + o[8] * tz);
    o[13] = -(o[1] * tx + o[5] * ty + o[9] * tz);
    o[14] = -(o[2] * tx + o[6] * ty + o[10] * tz);
}

// The fighters alone into the bound wire target: the stage's draws dropped (the scene pass's "fighters alone" leaves the stage drawn: the draw
// suppress is the caller's, as models_draw_match sets it; the fighters' pass lifts it for their draws).
static void wire_fighters(Models *m, const FSession *s, const World *prev, f32 alpha, const CameraPersp *cam, f32 aspect)
{
    mesh_set_suppress(true);
    models_draw_scene_world(m, s, &P.cur->world, prev, alpha, cam, aspect, D.tw, D.th, 2);
    mesh_set_suppress(false);
}

void nightscene_pre_frame(Models *m, const FSession *s)
{
    static u64 last_ns;
    if (getenv("SM_NS_SLEEP")) SDL_Delay((u32)atoi(getenv("SM_NS_SLEEP")));   // dev: pacing (headless runs aren't)
    if (s) s_cam_seed = s->st.seed ^ (s->st.match_count * 0x85EBCA6Bu) ^ nightpool_reroll_count();   // (the scenes' camera presets)
    const u64 t_in = SDL_GetTicksNS();
    const f64 gap_ms = last_ns ? (f64)(t_in - last_ns) * 1e-6 : 0.0;
    last_ns = t_in;
    D.drew = false;
    if (!m || !nightscene_active(s)) return;
    s_cfg.mat = nightscene_pick_mat(s);
    const MatchAssets *as = fsession_match_assets(s);
    if (!as || !as->stage_game) return;
    s32 scene;
    f32 u, len;
    if (!scene_at(s->st.timer, &scene, &u, &len)) return;
    const Rec *r = &R.r[scene];
    const f32 sm = slowmo_now();
    f32 T = remap(r, sm, u);
    if (T > (f32)r->n - 0.001F) T = (f32)r->n - 0.001F;
    if (T < 0.0F) T = 0.0F;
    const u32 base = (u32)floorf(T);
    const f32 alpha = T - (f32)base;
    if (!seek(s, scene, base + 1u)) return;
    const World *prev = P.prv_at == (s32)base ? &P.prv->world : NULL;
    // a new scene (or another match / draw): its image
    if (scene != D.last_scene || D.last_match != s->st.match_count || D.last_seed != s->st.seed || D.last_ver != nightpool_version()) {
        // every scene's image loaded at once, the first time (an upload made mid-show, between the scenes' frames, has blanked whole frames
        // on the gpu backend: so none are), then the one on show
        if (D.last_match != s->st.match_count || D.last_seed != s->st.seed || D.last_ver != nightpool_version())
            for (s32 i = 0; i < R.n; i++)
                if (R.r[i].whole) pick_image(s, &R.r[i]);
        D.last_scene = scene, D.last_match = s->st.match_count, D.last_seed = s->st.seed, D.last_ver = nightpool_version();
        pick_image(s, r);
    }
    // the camera: the tracked point, turned and tilted
    const f32 kst = sm_game_scale(as, as->stage_game, P.cur->world.rules.xg_size);
    CameraPersp cam = { 0 };
    f32 dist = 1.0F;
    scene_camera(r, T, kst, &cam, &dist);
    s_cur_fovy = cam.fovy_deg;
    f32 tp[3] = { cam.at.x, cam.at.y, cam.at.z };
    D.near_min = 0.2F * dist;   // (nearer than a fifth of the way to the fighter: a backdrop quad drawn by the near plane, not the stage)
    // the targets: the scenes' 4:3, or (the wire look) NS_H tall and as wide as the window
    D.wire = nightvar_pick(s) == NV_SCENESWIRE;
    {
        struct TSet *ts = &D.sets[D.wire ? 1 : 0];
        u32 tw = NS_W;
        if (D.wire) {
            tw = (u32)(s_view_aspect * (f32)NS_H / 8.0F + 0.5F) * 8u;
            tw = tw < NS_WIDE_MIN ? NS_WIDE_MIN : tw > NS_WIDE_MAX ? NS_WIDE_MAX : tw;
        }
        if (ts->w != tw) {   // (first use, or the window changed shape)
            mesh_target_destroy(ts->col), mesh_target_destroy(ts->spos), mesh_target_destroy(ts->fpos), mesh_target_destroy(ts->wa), mesh_target_destroy(ts->wb);
            memset(ts, 0, sizeof *ts);
            ts->w = tw;
        }
        D.col = ts->col, D.spos = ts->spos, D.fpos = ts->fpos, D.wa = ts->wa, D.wb = ts->wb;
        D.tw = tw, D.th = NS_H;
    }
    const f32 aspect = (f32)D.tw / (f32)D.th;
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(&cam, aspect, 1.0F, view, proj, vp);
    mat4_inverse_rigid(view, D.inv);
    D.eye[0] = cam.eye.x, D.eye[1] = cam.eye.y, D.eye[2] = cam.eye.z;
    // the fade at a scene's ends
    const f32 fin = u / (f32)NS_FADE, fout = (len - u) / (f32)NS_FADE;
    D.fade = fin < fout ? fin : fout;
    if (D.fade > 1.0F) D.fade = 1.0F;
    if (D.fade < 0.0F) D.fade = 0.0F;
    // the stage's middle and size (its collision geometry's), and the projectors round it
    const StageRect *b = &as->stage.bounds;
    const f32 hw = b->right > b->left ? 0.5F * (b->right - b->left) : 100.0F;
    const f32 c[3] = { b->right > b->left ? 0.5F * (b->left + b->right) : 0.0F, b->top > b->bottom ? 0.5F * (b->top + b->bottom) : 0.0F, 0.0F };
    D.ctr[0] = c[0], D.ctr[1] = c[1], D.ctr[2] = c[2], D.ctr[3] = hw;
    D.npj = projectors(c, hw, D.pj);
    fit_plane(r, kst, hw, aspect, D.img ? D.img_aspect : 1.0F, &D.plane);
    // the three passes
    if (!D.col) D.col = mesh_target_create_float(D.tw, D.th);
    if (!D.spos) D.spos = mesh_target_create_float(D.tw, D.th);
    if (!D.fpos) D.fpos = mesh_target_create_float(D.tw, D.th);
    if (!D.col || !D.spos || !D.fpos) return;
    {
        struct TSet *ts = &D.sets[D.wire ? 1 : 0];
        ts->col = D.col, ts->spos = D.spos, ts->fpos = D.fpos;
    }
    if (D.wire) {   // the wire look: the fighters' mask and depth (the silhouette term), the wire layers; the stage's projection pass is not needed
        const NsWire wl = wire_look();
        if (!D.wa) D.wa = mesh_target_create_float(D.tw, D.th);
        if (!D.wb) D.wb = mesh_target_create_float(D.tw, D.th);
        if (!D.wa || !D.wb) return;
        D.sets[1].wa = D.wa, D.sets[1].wb = D.wb;
        mesh_target_begin(D.fpos, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(MESH_CAPTURE_POSITION);
        models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 2);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(D.fpos);
        // (the eye position of everything: the canny edges' reveal reads its depth)
        mesh_target_begin(D.spos, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(MESH_CAPTURE_POSITION);
        models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 0);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(D.spos);
        // the depth falloff's marks (eye depth): the near one just in front of the fighters (the camera tracks them: its interest point's depth), the
        // far one past the stage's back edge (its bounds' far corners); what lies past the stage's back edge is the backdrop
        const f32 fx = cam.at.x - cam.eye.x, fy = cam.at.y - cam.eye.y, fz = cam.at.z - cam.eye.z;
        const f32 fl = sqrtf(fx * fx + fy * fy + fz * fz), ifl = fl > 1e-4F ? 1.0F / fl : 0.0F;
        const f32 fdep = fl;
        f32 sback = fdep;
        for (s32 k = 0; k < 4; k++) {
            const f32 px = (k & 1 ? b->right : b->left) - cam.eye.x, py = (k & 2 ? b->top : b->bottom) - cam.eye.y, pz = -cam.eye.z;
            const f32 dp = (px * fx + py * fy + pz * fz) * ifl;
            if (dp > sback) sback = dp;
        }
        const f32 hw_s = hw > 1.0F ? hw : 1.0F;
        const f32 dn = fdep + wl.dnear * hw_s, df = sback + wl.dfar * hw_s;
        const f32 span = df > dn + 1e-3F ? df - dn : 1e-3F;
        const f32 bt0 = SDL_clamp((sback - dn) / span, 0.0F, 0.95F);
        // the reveal: a front sweeping through the depth fractions (the falloff's scale), the lines and the edges showing on the side it has passed
        const f32 tsec = (f32)s->st.timer * (1.0F / 60.0F);
        f32 front = 1e4F, band = 0.0F;
        if (wl.rv_secs > 0.0F) {
            static f32 at = -2.0F;
            if (at < -1.5F) at = envf("REVEAL_AT", -1.0F);   // (dev: hold the reveal at this progress)
            const f32 p = at >= 0.0F ? SDL_min(at, 1.0F) : SDL_clamp((tsec - wl.rv_delay) / wl.rv_secs, 0.0F, 1.0F), e = p * p * (3.0F - 2.0F * p);
            const f32 bw = SDL_max(wl.rv_band, 0.02F), lo = -bw - 0.15F, hi = 1.1F + bw;
            if (wl.rv_dir < 0.5F) {   // near to far
                band = bw, front = p >= 1.0F ? 1e4F : lo + (hi - lo) * e;
            } else {                  // far to near
                band = -bw, front = p >= 1.0F ? -1e4F : (hi + 0.1F) + (lo - hi - 0.1F) * e;
            }
        }
        D.rvq[0] = dn, D.rvq[1] = 1.0F / span, D.rvq[2] = front, D.rvq[3] = band;
        {   // the framing lines
            const f32 asp = aspect, pl = wl.ln_secs > 0.0F ? SDL_clamp(tsec / wl.ln_secs, 0.0F, 1.0F) : 1.0F;
            const f32 c0 = wl.ln_inset;
            const f32 c1 = wl.ln_layout == 1 ? 1.0F - wl.ln_inset : asp - c0;
            D.ln[0] = asp, D.ln[1] = wl.ln_layout >= 0 ? wl.ln_bright : 0.0F, D.ln[2] = (f32)(wl.ln_layout == 1), D.ln[3] = pl * pl * (3.0F - 2.0F * pl);
            D.ln[4] = c0, D.ln[5] = c1, D.ln[6] = tsec, D.ln[7] = (f32)wl.ln_dir;
        }
        f32 wp[12] = { dn, 1.0F / span, wl.depth_w, wl.depth_a, wl.stage_w, wl.stage_a, wl.bg_w, wl.bg_a, bt0, band, 0.0F, front };
        mesh_set_capture_tag((u32)(wl.width * 16.0F + 0.5F));
        mesh_target_begin(D.wa, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(MESH_CAPTURE_WIRE);   // (both into one target, the stage first: the fighters' surfaces overwrite its lines behind them)
        wp[10] = 0.0F, mesh_set_capture_wire(wp);
        models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 1);
        wp[10] = 1.0F, mesh_set_capture_wire(wp);
        wire_fighters(m, s, prev, alpha, &cam, aspect);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(D.wa);
        mesh_target_begin(D.wb, 0.0F, 0.0F, 0.0F);
        if (wl.xray > 0.0F) {
            mesh_set_capture(MESH_CAPTURE_WIRE_XRAY);
            wp[10] = 0.0F, mesh_set_capture_wire(wp);
            models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 1);
            wp[10] = 1.0F, mesh_set_capture_wire(wp);
            wire_fighters(m, s, prev, alpha, &cam, aspect);
            mesh_set_capture(MESH_CAPTURE_OFF);
        }
        mesh_target_end(D.wb);
        mesh_set_capture_tag(0);
    } else if ((s_cfg.mat != NS_MAT_PROJ || s_cfg.proj) && s_cfg.strength > 0.0F) {
        mesh_target_begin(D.spos, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(MESH_CAPTURE_POSITION);
        models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 1);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(D.spos);
        mesh_target_begin(D.fpos, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(MESH_CAPTURE_POSITION);
        models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 2);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(D.fpos);
    }
    mesh_target_begin(D.col, 0.0F, 0.0F, 0.0F);
    const bool drew = models_draw_scene_world(m, s, &P.cur->world, prev, alpha, &cam, aspect, D.tw, D.th, 0);
    mesh_target_end(D.col);
    if (!drew) return;
    D.drew = true;
    if (getenv("SM_NS_DUMP") && s->st.timer == (u32)atoi(getenv("SM_NS_DUMP"))) {   // dev: the scene target as a PNG at that results tick
        f32 *px = malloc((size_t)D.tw * D.th * 16);
        u8 *png = malloc((size_t)D.tw * D.th * 4);
        if (px && png && mesh_target_read(D.col, px)) {
            for (u32 y = 0; y < D.th; y++)
                for (u32 x = 0; x < D.tw; x++)
                    for (int c = 0; c < 4; c++) {
                        const f32 v = px[((size_t)(D.th - 1 - y) * D.tw + x) * 4 + (size_t)c];
                        png[((size_t)y * D.tw + x) * 4 + (size_t)c] = c == 3 ? 255 : (u8)(v < 0 ? 0 : v > 1 ? 255 : v * 255.0F);
                    }
            char fn[600];
            snprintf(fn, sizeof fn, "%s/ns_col_%u.png", getenv("SM_NS_DUMP_DIR") ? getenv("SM_NS_DUMP_DIR") : ".", (unsigned)s->st.timer);
            rm_write_png(fn, png, D.tw, D.th);
            SDL_Log("nightscene: dumped %s", fn);
        }
        free(px), free(png);
    }
    if (getenv("SM_NS_TRACE")) {   // dev: the scene's state now and then ($SM_NS_TRACE=N: every N frames)
        static u32 tf;
        if (tf++ % (getenv("SM_NS_TRACE") && atoi(getenv("SM_NS_TRACE")) > 1 ? (u32)atoi(getenv("SM_NS_TRACE")) : 30u) == 0)
            SDL_Log("nightscene: trace (frame gap %.1f ms, this %.1f ms) tick %llu t %u scene %d u %.1f T %.2f/%u fade %.2f eye (%.1f %.1f %.1f) plane (%.1f %.1f %.1f) %.1f x %.1f", gap_ms, (double)(SDL_GetTicksNS() - t_in) * 1e-6,
                    (unsigned long long)s->st.tick, (unsigned)s->st.timer, (int)scene, (double)u, (double)T, r->n, (double)D.fade, (double)D.eye[0], (double)D.eye[1], (double)D.eye[2], (double)D.plane.c[0], (double)D.plane.c[1],
                    (double)D.plane.c[2], (double)D.plane.r[3], (double)D.plane.u[3]);
    }
    static s32 logged = -1;
    if (logged != scene) {
        logged = scene;
        SDL_Log("nightscene: showing scene %d (P%d on P%d%s), %.0f results ticks; camera \"%s\" on (%.1f, %.1f, %.1f), %d projector(s), the stage %.0f wide about %.0f, %.0f",
                (int)scene + 1, r->w.attacker + 1, r->w.victim + 1, r->w.kill ? ", a KO" : "", (double)len, kScPreset[sc_preset_for((s32)(r - R.r))].name, (double)tp[0], (double)tp[1], (double)tp[2], (int)D.npj,
                (double)(2.0F * hw), (double)c[0], (double)c[1]);
    }
}

#ifdef SM_GPU
// The scene with the image thrown onto its stage (nightscene.h). The targets hold GL's orientation (v = 1 the top).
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
    "uniform sampler2D u_spos;\n"
    "uniform sampler2D u_fpos;\n"
    "uniform sampler2D u_img;\n"
    "uniform mat4 u_inv;\n"      // eye -> world (the stage's units)
    "uniform vec4 u_eye;\n"      // the camera (world); w: the fade
    "uniform vec4 u_cfg;\n"      // strength, blend, shade, facing exponent
    "uniform vec4 u_cfg2;\n"     // falloff, reach (units), projectors, the image's aspect
    "uniform vec4 u_ctr;\n"      // the stage's middle; w: the shape
    "uniform vec4 u_pp[5];\n"    // each projector: its spot (square, lens) or its half sphere's centre; w: its size
    "uniform vec4 u_pf[5];\n"    // its axis (square, lens: the way it throws; dome: toward its shell)
    "uniform vec4 u_pr[5];\n"
    "uniform vec4 u_pu[5];\n"
    "uniform vec4 u_dbg;\n"     // x 1: the debug quadrants (SM_NS_DEBUG)
    "uniform vec4 u_eye2;\n"    // x: the nearest depth that counts (the stage's units); yz: a texel; w: tile
    "uniform vec4 u_plc;\n"     // BUMP: the image plane's centre (world); w: the material (0 bump, 1 projectors)
    "uniform vec4 u_plr;\n"     // its right (w: half width)
    "uniform vec4 u_plu;\n"     // its up (w: half height)
    "uniform vec4 u_cam;\n"     // tan(fovy / 2), aspect, the plane behind (1), the displacement's scale
    "uniform vec4 u_b0;\n"      // the look's bump amount, bump, blur (texels), dispersion
    "uniform vec4 u_b1;\n"      // specular, rim, saturation, shininess
    "uniform vec4 u_b2;\n"      // roughness's blur (texels), exposure, cap, chroma
    "uniform vec4 u_soft;\n"    // BUMP: the softening (NS_SOFT_*), its disc's radius (texels)
    "uniform vec4 u_mat;\n"     // the stage material (NS_MAT_*), its roughness, env source, extra (CHROME: warp; BRUSHED: the env's share)
    "uniform vec4 u_mt;\n"      // its tint
    "uniform vec4 u_md;\n"      // BRUSHED: the grain's direction (world)
    "uniform vec4 u_b3;\n"      // the image's mean colour (linear); w: the push's sign (the look's flip)
    "layout(location = 0) out vec4 o;\n"
    // the image plane as seen through screen point suv (GL uv), linear light
    "vec3 plane_at(vec2 suv) {\n"
    "  vec2 nd = suv * 2.0 - 1.0;\n"
    "  vec3 dw = mat3(u_inv) * vec3(nd.x * u_cam.x * u_cam.y, nd.y * u_cam.x, -1.0);\n"
    "  vec3 N = cross(u_plr.xyz, u_plu.xyz);\n"
    "  float den = dot(dw, N);\n"
    "  if (abs(den) < 1e-6) return u_b3.rgb;\n"
    "  float t = dot(u_plc.xyz - u_eye.xyz, N) / den;\n"
    "  if (t <= 0.0) return u_b3.rgb;\n"
    "  vec3 h = u_eye.xyz + dw * t - u_plc.xyz;\n"
    "  vec2 q = vec2(dot(h, u_plr.xyz) / u_plr.w, dot(h, u_plu.xyz) / u_plu.w) * 0.5 + 0.5;\n"
    "  return pow(texture(u_img, vec2(q.x, 1.0 - q.y)).rgb, vec3(2.2));\n"
    "}\n"
    // ...blurred over about r texels (the look's roughness: the old compositor's mip level)
    "vec3 plane_blur(vec2 suv, float r) {\n"
    "  if (r < 0.75 || u_dbg.y == 2.0) return plane_at(suv);\n"
    "  vec3 a = vec3(0.0);\n"
    "  for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) a += plane_at(suv + vec2(float(i), float(j)) * r * u_eye2.yz);\n"
    "  return a / 9.0;\n"
    "}\n"
    // the stage's eye-space normal at uv (toward the camera: +z), from its neighbours tx apart; z 0: not the stage
    "vec3 nrm_e(vec2 uv, vec2 tx) {\n"
    "  vec4 p = texture(u_spos, uv);\n"
    "  if (p.a < 0.5 || p.z >= -u_eye2.x) return vec3(0.0);\n"
    "  vec4 r = texture(u_spos, uv + vec2(tx.x, 0.0)), l = texture(u_spos, uv - vec2(tx.x, 0.0));\n"
    "  vec4 u = texture(u_spos, uv + vec2(0.0, tx.y)), d = texture(u_spos, uv - vec2(0.0, tx.y));\n"
    "  vec3 dx = abs(r.z - p.z) < abs(l.z - p.z) ? r.xyz - p.xyz : p.xyz - l.xyz;\n"
    "  vec3 dy = abs(u.z - p.z) < abs(d.z - p.z) ? u.xyz - p.xyz : p.xyz - d.xyz;\n"
    "  vec3 n = cross(dx, dy);\n"
    "  if (length(n) < 1e-8) return vec3(0.0, 0.0, 1.0);\n"
    "  n = normalize(n);\n"
    "  return dot(n, -p.xyz) < 0.0 ? -n : n;\n"
    "}\n"
    // the shiny render's height: a bulge (what faces the camera is high) plus the key light's shape (nightpic.cpp bump_for)
    "const vec3 kL1 = vec3(-0.4487, 0.5983, 0.6582), kL2 = vec3(0.7036, 0.1508, -0.7036);\n"
    "float bump_h(vec3 n, float hc) { return n.z == 0.0 && n.x == 0.0 && n.y == 0.0 ? hc : 0.7 * n.z + 0.5 * max(dot(n, kL1), 0.0); }\n"
    "float srgb1(float v) { v = clamp(v, 0.0, 1.0); return v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055; }\n"
    "vec3 srgb(vec3 v) { return vec3(srgb1(v.r), srgb1(v.g), srgb1(v.b)); }\n"
    "vec3 srgb_inv(vec3 v) { return pow(max(v, 0.0), vec3(2.2)); }\n"
    // the material (sRGB) for eye normal nn, the bump height's slope (per texel), the image's blur (texels)
    "vec3 bump_mat(vec3 nn, float gx, float gy, float rblur) {\n"
    "  vec2 tx = u_eye2.yz;\n"
    "  float sc = 1280.0 / 960.0 * u_cam.w * u_b3.w;\n"
    "  vec2 push = (nn.xy * u_b0.x * 45.0 + vec2(gx, gy) * u_b0.y * 700.0) * sc * tx;\n"
    "  vec3 col;\n"
    "  for (int c = 0; c < 3; c++) {\n"   // dispersion: each channel a little farther along the push
    "    float kc = 1.0 + u_b0.w * float(c - 1) * 1.6;\n"
    "    col[c] = plane_blur(v_uv + push * kc, rblur)[c];\n"
    "  }\n"
    "  float ly = dot(col, vec3(0.2126, 0.7152, 0.0722));\n"
    "  const vec3 silver = vec3(0.80, 0.88, 1.0);\n"
    "  vec3 v = ly + (col - ly) * u_b1.z;\n"
    "  v = mix(v, (ly + (v - ly) * mix(0.45, 1.0, clamp(u_b2.w, 0.0, 1.0))) * silver, clamp(u_b2.z, 0.0, 1.0));\n"
    "  v = max(v, 0.0) * u_b2.y;\n"
    "  vec3 Hh = normalize(kL1 + vec3(0.0, 0.0, 1.0)), H2 = normalize(kL2 + vec3(0.0, 0.0, 1.0));\n"
    "  float spec = (pow(max(dot(nn, Hh), 0.0), u_b1.w) + 0.35 * pow(max(dot(nn, H2), 0.0), u_b1.w * 0.5)) * u_b1.x;\n"
    "  float fr = pow(1.0 - clamp(nn.z, 0.0, 1.0), 3.0) * u_b1.y;\n"
    "  vec3 tint = 0.35 + 0.65 * u_b3.rgb / max(dot(u_b3.rgb, vec3(0.2126, 0.7152, 0.0722)), 0.02) * 0.5;\n"
    "  v += spec + fr * tint;\n"
    // (the soft shoulder; x / (1 + x) rather than tanh, whose large arguments overflow to NaN on some GPUs: a NaN here spread through the
    // screen's later blurs and blanked the whole frame)
    "  for (int c = 0; c < 3; c++) { float x = max(v[c] - 0.8, 0.0) / 0.2; v[c] = v[c] < 0.8 ? v[c] : 0.8 + 0.2 * x / (1.0 + x); }\n"
    "  return srgb(v);\n"
    "}\n"
    // --- CHROME / BRUSHED: an environment indexed by a world direction
    "vec3 env_img(vec3 r) {\n"
    "  vec2 q = vec2(atan(r.z, r.x) / 6.2831853 + 0.5, acos(clamp(r.y, -1.0, 1.0)) / 3.1415927);\n"
    "  return pow(texture(u_img, q).rgb, vec3(2.2));\n"
    "}\n"
    "vec3 env_studio(vec3 r, float rough) {\n"   // a studio: a graded sky over a dark floor, softboxes, tinted by the image's mean colour
    "  float w = 0.06 + rough * 0.5;\n"
    "  float sky = smoothstep(-w, w, r.y);\n"
    "  vec3 mc = u_b3.rgb / max(dot(u_b3.rgb, vec3(0.2126, 0.7152, 0.0722)), 0.02);\n"
    "  vec3 tintc = mix(vec3(1.0), clamp(mc, 0.4, 2.0), 0.5);\n"
    "  vec3 col = mix(vec3(0.03, 0.03, 0.04), mix(vec3(0.14, 0.17, 0.23), vec3(0.02, 0.03, 0.07), clamp(r.y * 1.5, 0.0, 1.0)) * tintc, sky);\n"
    "  col += vec3(1.0, 0.95, 0.85) * 0.5 * exp(-pow(abs(r.y) / (0.05 + rough * 0.4), 2.0));\n"   // the horizon's bright line
    "  float az = atan(r.z, r.x);\n"   // a ring of tall softbox panels round the room
    "  col += vec3(1.6, 1.7, 1.9) * pow(max(cos(az * 3.0 + 0.6), 0.0), 10.0 / (0.3 + rough * 3.0)) * smoothstep(0.0, 0.25, r.y) * smoothstep(0.8, 0.4, r.y);\n"
    "  float ww = 0.16 + rough * 0.7;\n"
    "  vec3 b1 = normalize(vec3(-0.5, 0.55, 0.67)), b2 = normalize(vec3(0.75, 0.25, -0.6)), b3 = normalize(vec3(0.1, 0.95, 0.3));\n"
    "  col += vec3(4.0, 3.7, 3.4) * exp(-pow(acos(clamp(dot(r, b1), -1.0, 1.0)) / (ww * 0.6), 2.0));\n"
    "  col += vec3(1.2, 1.9, 3.2) * exp(-pow(acos(clamp(dot(r, b2), -1.0, 1.0)) / ww, 2.0));\n"
    "  col += vec3(2.0) * exp(-pow(acos(clamp(dot(r, b3), -1.0, 1.0)) / (ww * 1.6), 2.0));\n"
    "  return col;\n"
    "}\n"
    "vec3 env_at(vec3 r, float rough, float src) {\n"
    "  if (src > 0.5) return env_studio(r, rough);\n"
    "  if (rough < 0.03) return env_img(r);\n"
    "  vec3 t = normalize(cross(r, abs(r.y) > 0.9 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0))), b = cross(r, t);\n"
    "  vec3 a = env_img(r) * 0.2;\n"
    "  for (int i = 0; i < 4; i++) {\n"
    "    float an = 1.5707963 * float(i) + 0.4;\n"
    "    a += env_img(normalize(r + (t * cos(an) + b * sin(an)) * rough * 0.7)) * 0.2;\n"
    "  }\n"
    "  return a;\n"
    "}\n"
    "float hash1(float x) { return fract(sin(x * 127.1) * 43758.5453); }\n"
    "vec3 view_w(vec2 suv) {\n"
    "  vec2 nd = suv * 2.0 - 1.0;\n"
    "  return normalize(mat3(u_inv) * vec3(nd.x * u_cam.x * u_cam.y, nd.y * u_cam.x, -1.0));\n"
    "}\n"
    "vec3 shoulder(vec3 v) {\n"
    "  for (int c = 0; c < 3; c++) { float x = max(v[c] - 0.8, 0.0) / 0.2; v[c] = v[c] < 0.8 ? v[c] : 0.8 + 0.2 * x / (1.0 + x); }\n"
    "  return v;\n"
    "}\n"
    // the metals (sRGB): nn the eye normal, the bump height's slope
    "vec3 metal_mat(vec3 nn, float gx, float gy) {\n"
    "  vec3 V = view_w(v_uv);\n"
    "  mat3 Rm = mat3(u_inv);\n"
    "  float rough = clamp(u_mat.y, 0.0, 1.0);\n"
    "  float fr = pow(1.0 - clamp(nn.z, 0.0, 1.0), 5.0);\n"
    "  vec3 F = u_mt.rgb + (1.0 - u_mt.rgb) * fr;\n"
    "  vec3 col;\n"
    "  if (u_mat.x < 2.5 || u_mat.x > 3.5) {\n"   // CHROME (and GOLD: a tinted chrome): the bumps bend the mirror
    "    vec3 nb = normalize(nn + vec3(gx, gy, 0.0) * 60.0 * u_mat.w);\n"
    "    vec3 nw = normalize(Rm * nb);\n"
    "    col = env_at(reflect(V, nw), rough, u_mat.z) * F;\n"
    "  } else {\n"   // BRUSHED: the environment smeared along the grain, the lights' highlights stretched across it
    "    vec3 nw = normalize(Rm * nn);\n"
    "    vec3 T = u_md.xyz - nw * dot(u_md.xyz, nw);\n"
    "    T = length(T) > 1e-3 ? normalize(T) : normalize(cross(nw, vec3(0.0, 0.0, 1.0)) + vec3(1e-3));\n"
    "    vec3 B = cross(nw, T);\n"
    "    vec3 e = vec3(0.0);\n"
    "    for (int i = 0; i < 7; i++) e += env_at(reflect(V, normalize(nw + T * (float(i) - 3.0) * (0.06 + 0.5 * rough))), 0.25 + rough * 0.4, u_mat.z);\n"
    "    e /= 7.0;\n"
    "    vec3 Xw = (u_inv * vec4(texture(u_spos, v_uv).xyz, 1.0)).xyz;\n"
    "    float grain = 0.8 + 0.4 * hash1(floor(dot(Xw, B) * 0.9)) + 0.15 * hash1(floor(dot(Xw, B) * 4.0));\n"
    "    vec3 Te = transpose(Rm) * T;\n"
    "    vec3 Hh = normalize(kL1 + vec3(0.0, 0.0, 1.0)), H2 = normalize(kL2 + vec3(0.0, 0.0, 1.0));\n"
    "    float ex = mix(220.0, 14.0, rough);\n"
    "    float s1 = pow(sqrt(max(1.0 - pow(dot(Te, Hh), 2.0), 0.0)), ex) * max(dot(nn, kL1), 0.0);\n"
    "    float s2 = pow(sqrt(max(1.0 - pow(dot(Te, H2), 2.0), 0.0)), ex) * max(dot(nn, kL2), 0.0);\n"
    "    col = u_mt.rgb * (0.16 + 0.35 * max(dot(nn, kL1), 0.0)) * grain + u_mt.rgb * e * u_mat.w * F * grain + (s1 + 0.5 * s2) * mix(vec3(1.0), u_mt.rgb, 0.5) * grain * 0.7;\n"
    "  }\n"
    "  return srgb(shoulder(max(col, 0.0)));\n"
    "}\n"
    // the experiments (NS_MAT_IRID..HOLO; sRGB)
    "vec3 film(float c, float th) {\n"   // a thin film's interference colour at cos(angle) c, thickness th (a few wavelengths)
    "  float d = th * sqrt(max(1.0 - (1.0 - c * c) / 1.8, 0.0));\n"
    "  return 0.5 + 0.5 * cos(6.2831853 * d * vec3(1.0, 1.21, 1.46) + vec3(0.0, 1.9, 3.8));\n"
    "}\n"
    "vec3 fx_mat(vec3 nn, float gx, float gy) {\n"
    "  vec3 V = view_w(v_uv);\n"
    "  mat3 Rm = mat3(u_inv);\n"
    "  vec3 nw = normalize(Rm * normalize(nn + vec3(gx, gy, 0.0) * 20.0));\n"
    "  vec3 Xw = (u_inv * vec4(texture(u_spos, v_uv).xyz, 1.0)).xyz;\n"
    "  float c = clamp(nn.z, 0.0, 1.0), fr = pow(1.0 - c, 5.0);\n"
    "  vec3 col;\n"
    "  if (u_mat.x < 5.5) {\n"   // IRID: a mirror under an oil-slick film, its thickness wandering over the surface
    "    float th = 1.6 + 1.2 * sin(Xw.x * 0.11 + sin(Xw.y * 0.07) * 2.0) + 0.6 * sin(Xw.y * 0.23 - Xw.x * 0.05);\n"
    "    vec3 e = env_at(reflect(V, nw), 0.06, 1.0);\n"
    "    col = e * (0.25 + 1.1 * film(c, th)) + film(c, th + 0.5) * 0.08;\n"
    "  } else if (u_mat.x < 6.5) {\n"   // GLASS: dark tinted, the environment seen through it bent, a Fresnel reflection, bright edges
    "    vec3 tr = env_at(refract(V, nw, 0.66), 0.18, 1.0) * vec3(0.30, 0.52, 0.58);\n"
    "    vec3 rf = env_at(reflect(V, nw), 0.02, 1.0);\n"
    "    float F = 0.04 + 0.96 * fr;\n"
    "    col = mix(tr, rf, F) + vec3(0.5, 0.8, 0.9) * pow(1.0 - c, 3.0) * 0.6;\n"
    "  } else if (u_mat.x < 7.5) {\n"   // TOON: the stage's own colour, flattened, two light bands and a shadow band, ink where it turns away
    "    vec3 base = srgb_inv(texture(u_col, v_uv).rgb);\n"
    "    float lum = max(dot(base, vec3(0.299, 0.587, 0.114)), 1e-3);\n"
    "    vec3 hue = base / lum * 0.55;\n"
    "    float L = max(dot(nn, kL1), 0.0) * 0.85 + 0.15;\n"
    "    float band = L > 0.72 ? 1.15 : L > 0.38 ? 0.8 : 0.45;\n"
    "    col = hue * band;\n"
    "    if (c < 0.22) col *= 0.08;\n"   // (the ink)
    "  } else {\n"   // HOLO: dark glass lit at its rim, a world grid, scanlines, a little flicker of the lines
    "    vec2 g = abs(fract(Xw.xy / 8.0 + 0.5) - 0.5) * 8.0;\n"
    "    float grid = 1.0 - smoothstep(0.0, 0.45, min(g.x, g.y));\n"
    "    float scan = 0.65 + 0.35 * sin(gl_FragCoord.y * 1.4);\n"
    "    vec3 cy = vec3(0.15, 0.85, 1.0);\n"
    "    col = cy * (0.06 + 1.6 * pow(1.0 - c, 2.0) + 0.9 * grid) * scan + vec3(0.6, 0.2, 1.0) * 0.12 * fr;\n"
    "  }\n"
    "  return srgb(shoulder(max(col, 0.0)));\n"
    "}\n"
    "vec3 stage_mat(vec3 nn, float gx, float gy, float rblur) {\n"
    "  return u_mat.x < 1.5 ? bump_mat(nn, gx, gy, rblur) : u_mat.x < 4.5 ? metal_mat(nn, gx, gy) : fx_mat(nn, gx, gy);\n"
    "}\n"
    // --- the wire look: the wire layers over black, the canny edges on top (nightscene.c "the wire look")
    "uniform sampler2D u_wa;\n"
    "uniform sampler2D u_wb;\n"
    "uniform vec4 u_wl0;\n"     // the wire's colour; w: its strength (0: not the wire look)
    "uniform vec4 u_wl1;\n"     // the x-ray share, the low and high threshold, the blur's tap spacing
    "uniform vec4 u_wl2;\n"     // the edges' colour; w: their strength
    "uniform vec4 u_wl4;\n"     // the stage's and backdrop's wire colour; w: the edges away from a fighter, against the fighters'
    "uniform vec4 u_wl3;\n"     // the layers shown (0 both, 1 wire, 2 edges), the silhouette's weight, the glow
    "uniform vec4 u_wr0;\n"     // the reveal: the near mark's eye depth, 1 / span, the front, the band (signed: > 0 near to far, < 0 far to near, 0 none)
    "uniform vec4 u_wr1;\n"     // the framing lines: the aspect, brightness (0: none), layout (1: horizontal), the draw-on progress
    "uniform vec4 u_wr2;\n"     // the lines' cross positions (screen heights), the clock (seconds), the draw-on's direction
    "uniform vec4 u_wr3;\n"     // the strands' half width and waviness, -, -
    "uniform vec4 u_wr4;\n"     // the mask: its width (screen heights), the ragged edge's strength and scale, what is left at the line
    "uniform vec4 u_wr5;\n"     // the mask past the line (0 comes back, 1 stays dimmed), -, -, -
    "uniform vec4 u_wrc;\n"     // the lines' colour
    VFX_STRAND_FN
    "float revealed(float wtu) {\n"   // 1 where the front has passed (the same as the model pass's)
    "  float b = u_wr0.w;\n"
    "  return b > 0.0 ? 1.0 - smoothstep(u_wr0.z - b, u_wr0.z, wtu) : (b < 0.0 ? smoothstep(u_wr0.z, u_wr0.z - b, wtu) : 1.0);\n"
    "}\n"
    "float nz2h(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float nz2(vec2 p) {\n"   // value noise
    "  vec2 i = floor(p), f = fract(p);\n"
    "  f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(nz2h(i), nz2h(i + vec2(1.0, 0.0)), f.x), mix(nz2h(i + vec2(0.0, 1.0)), nz2h(i + vec2(1.0, 1.0)), f.x), f.y);\n"
    "}\n"
    // The framing lines: the nearest line's strand (rgb, a: how much of the line is drawn here) and the mask round the lines (1 clear, down to the minimum)
    "vec4 frame_lines(vec2 uv, out float mask) {\n"
    "  mask = 1.0;\n"
    "  if (u_wr1.y <= 0.0) return vec4(0.0);\n"
    "  bool hz = u_wr1.z > 0.5;\n"
    "  float asp = u_wr1.x;\n"
    "  float al = hz ? uv.x : 1.0 - uv.y, cr = hz ? 1.0 - uv.y : uv.x * asp;\n"   // along (0..1) and across (screen heights, from the top / left)
    "  float c0 = u_wr2.x, c1 = u_wr2.y;\n"
    "  bool second = abs(cr - c1) < abs(cr - c0);\n"
    "  float sd = cr - (second ? c1 : c0);\n"
    "  float outw = second ? sd : -sd;\n"   // (positive: toward the screen's edge)
    "  float dc = u_wr2.w < 0.5 ? abs(al - 0.5) * 2.0 : al;\n"   // the draw-on's distance from where it starts
    "  float pr = u_wr1.w * 1.2;\n"
    "  float rl = 1.0 - smoothstep(pr - 0.2, pr, dc);\n"
    "  float t = u_wr2.z;\n"
    // the mask
    "  float W = u_wr4.x;\n"
    "  vec2 np = vec2(sd, al * (hz ? asp : 1.0)) * u_wr4.z;\n"
    "  float n = 0.6 * nz2(np + vec2(t * 0.25, t * 0.4)) + 0.4 * nz2(np * 2.3 + vec2(7.1 - t * 0.3, 3.7 + t * 0.7));\n"
    "  float q = abs(sd) / W + (n - 0.5) * u_wr4.y;\n"
    "  float dim = mix(u_wr4.w, 1.0, smoothstep(0.0, 1.0, q));\n"
    "  if (outw > 0.0) dim = mix(dim, u_wr4.w, u_wr5.x * smoothstep(0.0, 0.6, outw / W));\n"
    // the outer side: black past the line, its edge ragged with the same noise, so the line reads as the mask's border
    "  float ob = smoothstep(-0.25, 0.25, outw / W * 2.0 + (n - 0.5) * u_wr4.y * 1.4);\n"
    "  dim *= 1.0 - u_wr5.y * ob;\n"
    "  mask = mix(1.0, dim, rl);\n"
    // the strand
    "  float hq = u_wr3.x * mix(0.4, 1.0, rl);\n"
    "  float d = sd / hq;\n"
    "  if (abs(d) > 1.2 || rl <= 0.001) return vec4(0.0);\n"
    "  vec2 st = strand(al, d, 1.0 + (second ? 1.713 : 0.0), t, 0.8, u_wr3.y);\n"
    "  float body = st.x, core = st.y;\n"
    "  float b = (0.55 * (body - 0.75 * core) + 0.1875 * core) * 0.8 * 1.6 * u_wr1.y * rl;\n"
    "  float hot = clamp(core, 0.0, 1.0) * 0.2;\n"
    "  return vec4(mix(u_wrc.rgb, vec3(1.0), hot) * b, 1.0);\n"
    "}\n"
    "float cfield(vec2 uv) {\n"   // the detector's field: the render's luminance plus the fighters' silhouette
    "  float l = dot(texture(u_col, uv).rgb, vec3(0.299, 0.587, 0.114));\n"
    "  vec4 fp = texture(u_fpos, uv);\n"
    "  return l + u_wl3.y * (fp.a > 0.5 && fp.z < -u_eye2.x ? 1.0 : 0.0);\n"
    "}\n"
    // (only the model pass's own surfaces count: g 1, b 0; a backdrop image blitted into the target by another path leaves its colours there)
    "float wmask(vec4 w) { return w.g > 0.99 && w.b < 0.01 ? w.r : 0.0; }\n"
    "vec3 wire_look(float fmask) {\n"
    "  float F[49];\n"
    "  vec2 st = u_eye2.yz * u_wl1.w;\n"
    "  for (int j = 0; j < 7; j++) for (int i = 0; i < 7; i++) F[j * 7 + i] = cfield(v_uv + vec2(float(i - 3), float(j - 3)) * st);\n"
    // the gaussian (1 2 1 over 1 2 1) at the 5x5 centres, then Sobel at the 3x3 centres inside them, then the magnitudes there
    "  float B[25];\n"
    "  for (int j = 0; j < 5; j++) for (int i = 0; i < 5; i++) {\n"
    "    int k = (j + 1) * 7 + i + 1;\n"
    "    B[j * 5 + i] = (F[k - 8] + 2.0 * F[k - 7] + F[k - 6] + 2.0 * F[k - 1] + 4.0 * F[k] + 2.0 * F[k + 1] + F[k + 6] + 2.0 * F[k + 7] + F[k + 8]) / 16.0;\n"
    "  }\n"
    "  float M[9], GX[9], GY[9];\n"
    "  for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) {\n"
    "    int k = (j + 1) * 5 + i + 1;\n"
    "    float gx = (B[k - 4] + 2.0 * B[k + 1] + B[k + 6]) - (B[k - 6] + 2.0 * B[k - 1] + B[k + 4]);\n"
    "    float gy = (B[k + 4] + 2.0 * B[k + 5] + B[k + 6]) - (B[k - 6] + 2.0 * B[k - 5] + B[k - 4]);\n"
    "    GX[j * 3 + i] = gx, GY[j * 3 + i] = gy, M[j * 3 + i] = length(vec2(gx, gy)) * 0.25;\n"
    "  }\n"
    // non-maximum suppression along the gradient (quantised to four directions), then the double threshold: a weak edge stays only next to a strong one
    "  float gx = GX[4], gy = GY[4], ax = abs(gx), ay = abs(gy);\n"
    "  ivec2 d = ay < 0.4142 * ax ? ivec2(1, 0) : ay > 2.4142 * ax ? ivec2(0, 1) : ivec2(1, gx * gy > 0.0 ? 1 : -1);\n"
    "  float m = M[4];\n"
    "  float n0 = M[(1 + d.y) * 3 + 1 + d.x], n1 = M[(1 - d.y) * 3 + 1 - d.x];\n"
    "  float e = 0.0;\n"
    "  if (m >= n0 && m > n1 && m >= u_wl1.y) {\n"
    "    float strong = 0.0;\n"
    "    for (int k = 0; k < 9; k++) strong = max(strong, M[k]);\n"
    "    e = m >= u_wl1.z ? 1.0 : (strong >= u_wl1.z ? 0.7 : 0.0);\n"
    "    e *= smoothstep(u_wl1.y * 0.8, u_wl1.z, m) * 0.5 + 0.5;\n"
    "  }\n"
    "  float halo = u_wl3.z * smoothstep(u_wl1.y, u_wl1.z * 2.5, m);\n"
    "  vec4 ta = texture(u_wa, v_uv), tb = texture(u_wb, v_uv);\n"
    "  float wa = wmask(ta), wb = wmask(tb) * u_wl1.x;\n"
    "  float wc = clamp(max(wa, wb), 0.0, 1.0);\n"
    // (a fighter's line, 1 in the layer's alpha, in the wire's colour; the stage's and the backdrop's, 0.5, in theirs)
    "  float wf = wa >= wb ? step(0.75, ta.a) : step(0.75, tb.a);\n"
    // the edges at a fighter (its silhouette within a few pixels) keep their strength, the others' are weaker
    "  vec2 ft = u_eye2.yz * 2.5;\n"
    "  float fm = 0.0;\n"
    "  for (int k = 0; k < 9; k++) {\n"
    "    vec4 q = texture(u_fpos, v_uv + vec2(float(k % 3 - 1), float(k / 3 - 1)) * ft);\n"
    "    fm = max(fm, q.a > 0.5 && q.z < -u_eye2.x ? 1.0 : 0.0);\n"
    "  }\n"
    "  float ew = mix(u_wl4.w, 1.0, fm);\n"
    // the edges' reveal: the nearest depth within a pixel or two (a silhouette's edge is the fighter's, not the backdrop's)
    "  float ev = 1.0;\n"
    "  if (u_wr0.w != 0.0) {\n"
    "    float dmin = 1e6;\n"
    "    for (int k = 0; k < 9; k++) {\n"
    "      vec4 q = texture(u_spos, v_uv + vec2(float(k % 3 - 1), float(k / 3 - 1)) * u_eye2.yz * 2.0);\n"
    "      dmin = min(dmin, q.a > 0.5 && q.z < -u_eye2.x ? -q.z : 1e5);\n"
    "    }\n"
    "    ev = revealed((dmin - u_wr0.x) * u_wr0.y);\n"
    "    ev *= 1.0 + 1.6 * 4.0 * ev * (1.0 - ev);\n"   // (a flash where the front is)
    "  }\n"
    "  vec3 col = vec3(0.0);\n"
    "  if (u_wl3.x < 1.5) col += mix(u_wl4.rgb, u_wl0.rgb, wf) * u_wl0.w * wc;\n"
    "  if (u_wl3.x != 1.0) col += u_wl2.rgb * u_wl2.w * (e + halo * 0.5) * ew * ev;\n"
    "  return col * fmask;\n"
    "}\n"
    "void main() {\n"
    "  vec3 scene = texture(u_col, v_uv).rgb;\n"
    "  vec4 sp = texture(u_spos, v_uv), fp = texture(u_fpos, v_uv);\n"
    "  float mask = sp.a > 0.5 && sp.z < -u_eye2.x ? 1.0 : 0.0;\n"   // (not the backdrop quads drawn just past the near plane)
    "  if (fp.a > 0.5 && fp.z < -u_eye2.x && (fp.z > sp.z || sp.z >= -u_eye2.x)) mask = 0.0;\n"   // a fighter in front
    "  vec3 X = (u_inv * vec4(sp.xyz, 1.0)).xyz;\n"
    // the surface's normal from the neighbouring texels (the targets are smaller than the screen: screen derivatives go flat), each
    // side the one on the same surface (the nearer in depth)
    "  vec4 sr = texture(u_spos, v_uv + vec2(u_eye2.y, 0.0)), sl = texture(u_spos, v_uv - vec2(u_eye2.y, 0.0));\n"
    "  vec4 su = texture(u_spos, v_uv + vec2(0.0, u_eye2.z)), sd = texture(u_spos, v_uv - vec2(0.0, u_eye2.z));\n"
    "  vec3 dx = abs(sr.z - sp.z) < abs(sl.z - sp.z) ? sr.xyz - sp.xyz : sp.xyz - sl.xyz;\n"
    "  vec3 dy = abs(su.z - sp.z) < abs(sd.z - sp.z) ? su.xyz - sp.xyz : sp.xyz - sd.xyz;\n"
    "  vec3 ne = cross(dx, dy);\n"
    "  vec3 n = length(ne) > 1e-8 ? normalize(mat3(u_inv) * ne) : vec3(0.0, 1.0, 0.0);\n"
    "  if (dot(n, u_eye.xyz - X) < 0.0) n = -n;\n"
    "  if (length(X - u_ctr.xyz) > u_cfg2.y) mask = 0.0;\n"
    "  vec2 dbg_uv = vec2(0.0);\n"
    "  vec3 acc = vec3(0.0);\n"
    "  float wsum = 0.0, cov = 0.0;\n"
    "  int np = int(u_cfg2.z + 0.5), shape = int(u_ctr.w + 0.5);\n"
    "  for (int i = 0; i < 5; i++) {\n"
    "    if (i >= np) break;\n"
    "    vec3 P = u_pp[i].xyz, F = u_pf[i].xyz, R = u_pr[i].xyz, U = u_pu[i].xyz;\n"
    "    vec3 d = X - P, ray;\n"
    "    vec2 uv;\n"
    "    bool ok = true;\n"
    "    if (shape == 1) {\n"   // the half sphere: the shell's point behind X throws its ray through X to the centre
    "      vec3 dn = normalize(d);\n"
    "      float c = dot(dn, F);\n"
    "      ok = c > 0.0;\n"
    "      vec2 tg = vec2(dot(dn, R), dot(dn, U));\n"
    "      float th = acos(clamp(c, -1.0, 1.0)) / u_pp[i].w;\n"
    "      uv = 0.5 + 0.5 * th * tg / max(length(tg), 1e-5) * vec2(1.0, u_cfg2.w);\n"
    "      ray = -dn;\n"
    "    } else if (shape == 2) {\n"   // the lens: rays from a point through a frame
    "      float z = dot(d, F);\n"
    "      ok = z > 0.0;\n"
    "      uv = 0.5 + 0.5 * vec2(dot(d, R), dot(d, U) * u_cfg2.w) / (max(z, 1e-4) * u_pp[i].w);\n"
    "      ray = normalize(d);\n"
    "    } else {\n"   // the square: parallel rays along its axis
    "      ok = dot(d, F) > 0.0;\n"
    "      uv = 0.5 + 0.5 * vec2(dot(d, R), dot(d, U) * u_cfg2.w) / u_pp[i].w;\n"
    "      ray = F;\n"
    "    }\n"
    "    if (i == np / 2) dbg_uv = uv;\n"
    "    float f = dot(n, -ray);\n"
    "    if (!ok || f <= 0.0) continue;\n"
    "    vec2 e = smoothstep(vec2(0.0), vec2(0.01), uv) * smoothstep(vec2(0.0), vec2(0.01), 1.0 - uv);\n"
    "    float cv = u_eye2.w > 0.5 ? 1.0 : e.x * e.y;\n"
    "    if (u_eye2.w > 0.5) uv = fract(uv);\n"
    "    if (cv <= 0.0) continue;\n"
    "    float w = cv * (pow(f, u_cfg.w) + 1e-4);\n"
    "    float lit = mix(1.0, f, u_cfg2.x);\n"
    "    acc += w * lit * texture(u_img, vec2(uv.x, 1.0 - uv.y)).rgb;\n"
    "    wsum += w;\n"
    "    cov = max(cov, cv);\n"
    "  }\n"
    "  vec3 pc = wsum > 0.0 ? acc / wsum : vec3(0.0);\n"
    "  float lum = dot(scene, vec3(0.299, 0.587, 0.114));\n"
    "  int blend = int(u_cfg.y + 0.5);\n"
    "  vec3 res = blend == 1 ? scene + pc : blend == 2 ? scene * pc * 2.0 : pc * mix(1.0, clamp(lum * 2.2, 0.0, 2.0), u_cfg.z);\n"
    "  float k = clamp(u_cfg.x * mask * cov, 0.0, 1.0);\n"
    "  o = vec4(mix(scene, res, k) * u_eye.w, 1.0);\n"
    "  if (u_plc.w < 0.5) {\n"   // BUMP: the night picture's bump-reflect material on the stage, looking into the image plane
    "    bool fighter = fp.a > 0.5 && fp.z < -u_eye2.x && (fp.z > sp.z || sp.z >= -u_eye2.x);\n"
    "    vec3 outc = scene;\n"
    "    int soft = int(u_soft.x + 0.5);\n"
    "    vec3 bg = u_cam.z > 0.5 ? srgb(plane_at(v_uv)) : scene;\n"   // what is behind the stage: the plane (the sky) or the scene
    "    if (fighter) {\n"
    "    } else if (soft == 0 && mask > 0.5) {\n"
    "      vec2 tx = u_eye2.yz;\n"
    "      vec3 nn = nrm_e(v_uv, tx);\n"
    "      float hc = bump_h(nn, 0.0);\n"
    "      float rb = max(u_b0.z, 1.0);\n"
    "      float gx = 0.0, gy = 0.0;\n"
    "      if (u_dbg.y != 3.0) {\n"
    "      gx = (bump_h(nrm_e(v_uv + vec2(rb * tx.x, 0.0), tx), hc) - bump_h(nrm_e(v_uv - vec2(rb * tx.x, 0.0), tx), hc)) / (2.0 * rb + 1.0);\n"
    "      gy = (bump_h(nrm_e(v_uv + vec2(0.0, rb * tx.y), tx), hc) - bump_h(nrm_e(v_uv - vec2(0.0, rb * tx.y), tx), hc)) / (2.0 * rb + 1.0);\n"
    "      }\n"
    "      outc = mix(scene, stage_mat(nn, gx, gy, u_b2.x), clamp(u_cfg.x, 0.0, 1.0));\n"
    "    } else if (soft > 0 && (mask > 0.5 || soft >= 3)) {\n"
    // the softening (NS_SOFT_*): a disc of taps (a Vogel spiral, gaussian weights) over the stage's normals: their mean (rounded creases),
    // the bump height's least-squares slope, how much they disagree, and the stage's coverage and its gradient (toward the inside)
    "      vec2 tx = u_eye2.yz;\n"
    "      float R = max(u_soft.y, 1.0);\n"
    "      vec3 ns = vec3(0.0);\n"
    "      float W = 0.0, ws = 0.0, sh = 0.0, sx = 0.0, sy = 0.0, shx = 0.0, shy = 0.0, sxx = 0.0, syy = 0.0;\n"
    "      vec2 cg = vec2(0.0);\n"
    "      for (int i = 0; i < 16; i++) {\n"
    "        float r = R * sqrt((float(i) + 0.5) / 16.0), an = float(i) * 2.39996323;\n"
    "        vec2 off = r * vec2(cos(an), sin(an));\n"
    "        float w = exp(-2.0 * (r / R) * (r / R));\n"
    "        W += w;\n"
    "        vec2 tu = v_uv + off * tx;\n"
    "        vec4 tp = texture(u_spos, tu);\n"
    "        if (tp.a < 0.5 || tp.z >= -u_eye2.x || length((u_inv * vec4(tp.xyz, 1.0)).xyz - u_ctr.xyz) > u_cfg2.y) continue;\n"
    "        vec3 tn = nrm_e(tu, tx);\n"
    "        float h = bump_h(tn, 0.0);\n"
    "        ns += w * tn, ws += w, cg += w * off;\n"
    "        sh += w * h, sx += w * off.x, sy += w * off.y, shx += w * h * off.x, shy += w * h * off.y, sxx += w * off.x * off.x, syy += w * off.y * off.y;\n"
    "      }\n"
    "      float cov = W > 0.0 ? ws / W : 0.0;\n"
    "      if (ws > 0.0) {\n"
    "        vec3 nn = normalize(ns + vec3(0.0, 0.0, 1e-5));\n"
    "        float var = 1.0 - clamp(length(ns) / ws, 0.0, 1.0);\n"   // 0: the normals agree; toward 1 at creases
    "        float vx = sxx - sx * sx / ws, vy = syy - sy * sy / ws;\n"
    "        float gx = vx > 1e-4 ? (shx - sh * sx / ws) / vx : 0.0, gy = vy > 1e-4 ? (shy - sh * sy / ws) / vy : 0.0;\n"
    "        if (soft >= 4) {\n"   // PILLOW: near the silhouette the normal leans outward (a rounded rim)
    "          float e = 1.0 - abs(2.0 * cov - 1.0);\n"
    "          vec2 o2 = length(cg) > 1e-5 ? -normalize(cg) : vec2(0.0);\n"
    "          nn = normalize(nn + vec3(o2 * e * 1.2, 0.0));\n"
    "        }\n"
    "        float rr = soft >= 2 ? max(u_b2.x, var * 4.0 * R) : u_b2.x;\n"   // FROST: the image milky where the normals disagree
    "        vec3 m = stage_mat(nn, gx, gy, rr);\n"
    "        float a = mask > 0.5 ? 1.0 : smoothstep(0.0, 0.5, cov);\n"   // FEATHER: past the silhouette the material fades over the disc
    "        outc = mix(mask > 0.5 ? scene : bg, m, a * clamp(u_cfg.x, 0.0, 1.0));\n"
    "      } else if (u_cam.z > 0.5) outc = mix(scene, bg, clamp(u_cfg.x, 0.0, 1.0));\n"
    "    } else if (u_cam.z > 0.5) {\n"   // the sky: the plane itself
    "      outc = mix(scene, bg, clamp(u_cfg.x, 0.0, 1.0));\n"
    "    }\n"
    "    if (u_dbg.y == 1.0 && mask > 0.5) outc = vec3(1.0, 0.0, 1.0);\n"
    "    o = vec4(outc * u_eye.w, 1.0);\n"
    "  }\n"
    "  if (u_wl0.w > 0.0) {\n"
    "    float lm;\n"
    "    vec4 fl = frame_lines(v_uv, lm);\n"
    "    o = vec4(wire_look(lm) * u_eye.w + fl.rgb, 1.0);\n"
    "  }\n"
    "  o.rgb = clamp(o.rgb, 0.0, 1.0);\n"
    "  if (!(o.r == o.r) || !(o.g == o.g) || !(o.b == o.b)) o.rgb = vec3(0.0);\n"   // (never a NaN out of here)
    "  if (u_dbg.x > 1.5) { if (v_uv.x < 0.5) o = vec4(scene, 1.0); }\n"
    "  else if (u_dbg.x > 0.5) {\n"
    "    if (v_uv.x < 0.5 && v_uv.y >= 0.5) o = vec4(sp.a, clamp(-sp.z / 300.0, 0.0, 1.0), fp.a, 1.0);\n"
    "    else if (v_uv.x >= 0.5 && v_uv.y >= 0.5) o = vec4(fract(X / 40.0), 1.0);\n"
    "    else if (v_uv.x < 0.5) o = vec4(n * 0.5 + 0.5, 1.0);\n"
    "    else o = vec4(fract(dbg_uv * 4.0), mask * 0.5, 1.0);\n"
    "  }\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg comp; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.comp, kCompGLSL, false, NULL, "night scene")) {
        SDL_Log("nightscene: the composite didn't build");
        return false;
    }
    cg_warm(&G.comp, CG_OPAQUE, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    cg_warm(&G.comp, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

bool nightscene_showing(void) { return D.drew; }

void nightscene_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
#ifdef SM_GPU
    if (!D.drew || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    f32 x0 = c->x * xform[0] + xform[2], x1 = (c->x + c->w) * xform[0] + xform[2];
    f32 y0 = c->y * xform[1] + xform[3], y1 = (c->y + c->h) * xform[1] + xform[3];
    if (D.wire) x0 = -1.0F, x1 = 1.0F, y0 = xform[1] < 0.0F ? 1.0F : -1.0F, y1 = -y0;   // the wire look takes the whole window (its command is the window's: results_night_wide)
    const f32 qa[4] = { x0, y0, x1, y0 }, qb[4] = { x1, y1, x0, y1 };   // top left, top right, bottom right, bottom left
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const bool proj = s_cfg.proj && s_cfg.strength > 0.0F;
    const f32 eye[4] = { D.eye[0], D.eye[1], D.eye[2], D.fade };
    const f32 cfg[4] = { proj || s_cfg.mat != NS_MAT_PROJ ? s_cfg.strength : 0.0F, (f32)s_cfg.blend, s_cfg.shade, s_cfg.facing };
    const f32 cfg2[4] = { s_cfg.falloff, s_cfg.reach * D.ctr[3], (f32)D.npj, D.img ? D.img_aspect : 1.0F };
    const f32 ctr[4] = { D.ctr[0], D.ctr[1], D.ctr[2], (f32)s_cfg.shape };
    f32 pp[NS_MAX_PROJ * 4], pf[NS_MAX_PROJ * 4], pr[NS_MAX_PROJ * 4], pu[NS_MAX_PROJ * 4];
    memset(pp, 0, sizeof pp), memset(pf, 0, sizeof pf), memset(pr, 0, sizeof pr), memset(pu, 0, sizeof pu);
    for (s32 i = 0; i < D.npj; i++) memcpy(pp + i * 4, D.pj[i].p, 16), memcpy(pf + i * 4, D.pj[i].f, 16), memcpy(pr + i * 4, D.pj[i].r, 16), memcpy(pu + i * 4, D.pj[i].u, 16);
    cg_set(&u, &G.comp, "u_a", qa, 16), cg_set(&u, &G.comp, "u_b", qb, 16);
    cg_set(&u, &G.comp, "u_inv", D.inv, 64), cg_set(&u, &G.comp, "u_eye", eye, 16), cg_set(&u, &G.comp, "u_cfg", cfg, 16), cg_set(&u, &G.comp, "u_cfg2", cfg2, 16);
    cg_set(&u, &G.comp, "u_ctr", ctr, 16);
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("SM_NS_DEBUG") ? atoi(getenv("SM_NS_DEBUG")) : 0;
    const int dbgy = 0;
    const f32 dv[4] = { (f32)dbg, (f32)dbgy, 0, 0 };
    cg_set(&u, &G.comp, "u_dbg", dv, 16);
    const f32 e2[4] = { D.near_min, 1.0F / (f32)D.tw, 1.0F / (f32)D.th, s_cfg.tile ? 1.0F : 0.0F };
    cg_set(&u, &G.comp, "u_eye2", e2, 16);
    cg_set(&u, &G.comp, "u_pp", pp, sizeof pp), cg_set(&u, &G.comp, "u_pf", pf, sizeof pf), cg_set(&u, &G.comp, "u_pr", pr, sizeof pr), cg_set(&u, &G.comp, "u_pu", pu, sizeof pu);
    static int card = -1;
    if (card < 0) card = getenv("SM_NS_CARD") != NULL;   // dev: the test card whatever the pool holds
    MeshImage *img = D.img && !card ? D.img : test_card();
    {   // BUMP: the plane, the camera's lens, the look's material
        NightBump nb;
        nightpic_bump(&nb);
        const f32 plc[4] = { D.plane.c[0], D.plane.c[1], D.plane.c[2], s_cfg.mat != NS_MAT_PROJ ? 0.0F : 1.0F };
        const f32 cm[4] = { tanf(s_cur_fovy * 0.5F * 0.017453292519943295F), (f32)D.tw / (f32)D.th, s_cfg.behind && s_cfg.mat == NS_MAT_BUMP ? 1.0F : 0.0F, s_cfg.bump_scale };
        const f32 b0[4] = { nb.amt, nb.bump, nb.blur * (f32)NS_W / 960.0F, nb.disp };
        const f32 b1[4] = { nb.spec, nb.rim, nb.sat, nb.shin };
        const f32 lvl = nb.rough * 4.0F < 0.0F ? 0.0F : nb.rough * 4.0F > 4.0F ? 4.0F : nb.rough * 4.0F;
        const f32 b2[4] = { lvl > 0.0F ? 0.5F * powf(2.0F, lvl) * (f32)NS_W / 480.0F : 0.0F, nb.expo, nb.cap, nb.chroma };   // (its mips were of a 480-wide frame)
        const f32 b3[4] = { D.img_mean[0], D.img_mean[1], D.img_mean[2], nb.flip ? -1.0F : 1.0F };
        cg_set(&u, &G.comp, "u_plc", plc, 16), cg_set(&u, &G.comp, "u_plr", D.plane.r, 16), cg_set(&u, &G.comp, "u_plu", D.plane.u, 16);
        cg_set(&u, &G.comp, "u_cam", cm, 16), cg_set(&u, &G.comp, "u_b0", b0, 16), cg_set(&u, &G.comp, "u_b1", b1, 16), cg_set(&u, &G.comp, "u_b2", b2, 16);
        cg_set(&u, &G.comp, "u_b3", b3, 16);
        f32 mt[4] = { 0, 0, 0, 0 }, mm[4] = { (f32)s_cfg.mat, 0, 0, 0 }, md[4] = { 1, 0, 0, 0 };
        if (s_cfg.mat == NS_MAT_CHROME) {
            memcpy(mt, s_cfg.chrome_tint, 12), mm[1] = s_cfg.chrome_rough, mm[2] = getenv("SM_NS_ENV") ? (f32)atoi(getenv("SM_NS_ENV")) : (f32)s_cfg.chrome_env, mm[3] = s_cfg.chrome_warp;
        } else if (s_cfg.mat == NS_MAT_GOLD) {   // (a chrome: gold's reflectance, a little rough, the studio's lights)
            mt[0] = 1.0F, mt[1] = 0.76F, mt[2] = 0.33F, mm[1] = 0.16F, mm[2] = 1.0F, mm[3] = s_cfg.chrome_warp;
        } else if (s_cfg.mat >= NS_MAT_IRID) {
            mm[2] = 1.0F;
        } else if (s_cfg.mat == NS_MAT_BRUSHED) {
            const f32 a = s_cfg.brush_angle * 0.017453292519943295F;
            memcpy(mt, s_cfg.brush_tint, 12), mm[1] = s_cfg.brush_rough, mm[2] = (f32)s_cfg.brush_env_src, mm[3] = s_cfg.brush_env;
            md[0] = cosf(a), md[1] = sinf(a), md[2] = 0.0F, md[3] = 1.0F;
        }
        cg_set(&u, &G.comp, "u_mat", mm, 16), cg_set(&u, &G.comp, "u_mt", mt, 16), cg_set(&u, &G.comp, "u_md", md, 16);
        const f32 sf[4] = { (f32)s_cfg.soft, s_cfg.soft_r * (f32)NS_H / 720.0F, 0, 0 };
        cg_set(&u, &G.comp, "u_soft", sf, 16);
    }
    if (D.wire) {
        const NsWire wl = wire_look();
        const f32 w0[4] = { wl.wire_rgb[0], wl.wire_rgb[1], wl.wire_rgb[2], wl.wire_a > 0.0F ? wl.wire_a : 1e-4F };
        const f32 w1[4] = { wl.xray, wl.lo, wl.hi, SDL_max(wl.blur, 0.5F) };
        const f32 w2[4] = { wl.edge_rgb[0], wl.edge_rgb[1], wl.edge_rgb[2], wl.edge_a };
        const f32 w3[4] = { (f32)wl.layers, wl.sil, wl.glow, 0.0F };
        const f32 w4[4] = { wl.stage_rgb[0], wl.stage_rgb[1], wl.stage_rgb[2], wl.edge_bg };
        const f32 r1[4] = { D.ln[0], D.ln[1], D.ln[2], D.ln[3] }, r2[4] = { D.ln[4], D.ln[5], D.ln[6], D.ln[7] };
        const f32 r3[4] = { wl.ln_hw, wl.ln_am, 0.0F, 0.0F }, r4[4] = { wl.halo, wl.halo_noise, wl.halo_scale, wl.halo_min };
        const f32 r5[4] = { wl.halo_out, wl.outer, 0.0F, 0.0F }, rc[4] = { 0.36F, 0.62F, 1.0F, 0.0F };
        cg_set(&u, &G.comp, "u_wr0", D.rvq, 16), cg_set(&u, &G.comp, "u_wr1", r1, 16), cg_set(&u, &G.comp, "u_wr2", r2, 16), cg_set(&u, &G.comp, "u_wr3", r3, 16);
        cg_set(&u, &G.comp, "u_wr4", r4, 16), cg_set(&u, &G.comp, "u_wr5", r5, 16), cg_set(&u, &G.comp, "u_wrc", rc, 16);
        cg_set(&u, &G.comp, "u_wl4", w4, 16), cg_set(&u, &G.comp, "u_wl0", w0, 16), cg_set(&u, &G.comp, "u_wl1", w1, 16), cg_set(&u, &G.comp, "u_wl2", w2, 16), cg_set(&u, &G.comp, "u_wl3", w3, 16);
    }
    CgTex t[6] = {
        { "u_col", (SDL_GPUTexture *)mesh_target_native(D.col), true, false },
        { "u_spos", (SDL_GPUTexture *)mesh_target_native(D.spos), false, false },
        { "u_fpos", (SDL_GPUTexture *)mesh_target_native(D.fpos), false, false },
        { "u_img", (SDL_GPUTexture *)mesh_image_native(img), true, false },
        { "u_wa", (SDL_GPUTexture *)mesh_target_native(D.wire ? D.wa : D.col), false, false },
        { "u_wb", (SDL_GPUTexture *)mesh_target_native(D.wire ? D.wb : D.col), false, false },
    };
    cg_draw(&G.comp, cg_pipeline(&G.comp, CG_OPAQUE, cf, df, false), &u, t, 6, NULL, 6);
#else
    (void)c, (void)xform;
#endif
}

void nightscene_shutdown(void)
{
    nightscene_plan(NULL, 0);
    for (s32 i = 0; i < 2; i++) {
        struct TSet *ts = &D.sets[i];
        mesh_target_destroy(ts->col), mesh_target_destroy(ts->spos), mesh_target_destroy(ts->fpos), mesh_target_destroy(ts->wa), mesh_target_destroy(ts->wb);
    }
    for (s32 i = 0; i < NS_PICS; i++) mesh_image_destroy(s_pics[i].img);
    memset(s_pics, 0, sizeof s_pics);
    mesh_image_destroy(D.card);
    memset(&D, 0, sizeof D);
    D.last_scene = -1;
    free(P.cur), free(P.prv);
    P.cur = P.prv = NULL, P.scene = -1, P.prv_at = -1;
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.comp);
    memset(&G, 0, sizeof G);
#endif
}
