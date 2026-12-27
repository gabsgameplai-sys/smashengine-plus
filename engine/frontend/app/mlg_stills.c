// mlg_stills.c — see mlg_stills.h. The MLG final blow's stills: six of the match's own impacts, each replayed from the match log (nightrec.h) in super slow
// motion (about 1/20 to 1/11 of real speed, slowest at the contact) from a camera of its own that keeps moving, on the silhouette stage over the theme's
// background, graded (postfx.h PostGrade and its extension), a chromatic split and a white flash on the cut, a zoom punch, black bars.
//
// WHICH: derived from the log only (nightrec_hits: every landed hit, its attacker and victim, the damage, whether it KO'd), so every peer picks the
// same. Never the final blow nor anything within ST_EXCLUDE ticks (4 s) before it; each hit scores its damage, a KO, the victim's percent (a heavy
// launch) and a trade (the victim hitting back close by); the best are taken greedily, spaced apart (the spacing relaxes when the match is short), with a
// penalty on repeating an attacker, a victim or a pair, then shown in the match's order. Fewer than six: the best ones are shown again from other
// angles (the six cameras are all different, in a rotation from the session's seed). None at all: an orbit of the last stretch before the exclusion,
// the six shots six arcs of one circle round the fighters. No log (a match without one): the same orbit over the frozen final moment.
//
// HOW: a still is the log's Sim at its window's first tick (ST_PRE ticks before the impact), kept as a snapshot built over the FREEZE's frames
// (prepare: one still a frame, at most ST_BUILD_STEPS steps a frame; nothing hitches the cut). Playing it: two Sims, A at tick t and B at t + 1, stepped
// from the snapshot with the logged pads; the pose drawn is between them (models_draw_scene_world's prev / alpha). The slow-motion clock maps the
// shot's progress to a position in sim ticks (slow_pos); the sparks of the impact age on that same clock. Everything is a pure function of the close-up
// tick (a seek or a rollback re-derives it). Presentation only: nothing here reaches a session; the Sims are this module's own copies.
//
// The real effects of the game for the hit (sparks, flashes) belong to the session's effect adapters, which run only on the live match's own events and
// clock, so the impact's burst here is this module's own (spark_burst), not the game's.
#include "mlg_stills.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "gameend.h"
#include "killframe.h"
#include "mesh.h"
#include "models.h"
#include "nightrec.h"
#include "nightscene.h"
#include "hitmark.h"
#include "packplay.h"
#include "postfx.h"
#include "rmodel.h"
#include "sm_assets.h"
#include "sm_player.h"
#include "stagemod.h"
#include "themebd.h"
#include "tri2d.h"

#define ST_PRE 4u              // sim ticks before the impact a window starts
#define ST_POST 5u             // and after it
#define ST_N (ST_PRE + ST_POST)
#define ST_EXCLUDE 240u        // nothing within this many ticks before the final blow
#define ST_SLOW_K 0.30F        // the slow clock's swing: the speed is 1 +- this of its mean, slowest at the contact
#define ST_BUILD_STEPS 120     // a frame's sim steps while the snapshots are built
#define ST_PRESETS 6

// ---- the grade: four looks behind one enum, in one block -------------------------------------------------------------------------------------------
// $SM_MLG_GRADE picks one (a name or a number); the owner chooses the default from the sheet (research/ui/mlg_theme.md "The stills' grade").
typedef enum MlgGrade { MG_ORANGE_TEAL, MG_PINK_CYAN, MG_DEEP_FRIED, MG_NIGHT_VISION, MG_GRADES } MlgGrade;
static const struct {
    const char *name;
    PostGrade g;        // sat, contrast, tint, (flash set per frame), bloom
    PostGradeX x;       // shadows, highlights, sharpen, (split / roll / zoom set per frame), vignette
} kGrade[MG_GRADES] = {
    // orange and teal: the background desaturated, then its luminance mapped to a ramp (deep teal shadows, warm neutral mids, orange highlights); the bodies keep
    // most of their own colours, lifted. (The bodies are told apart by the scene's depth: the gpu backend; on the gl one they take the background's grade.)
    { "orange and teal", { true, 0.05F, 1.30F, { 0.92F, 0.92F, 0.92F }, 0.0F, 1.0F, 0.0F, NULL, NULL },
      { { 0.18F, 1.05F, 1.00F }, { 1.45F, 0.70F, 0.20F }, 0.30F, 0.0F, 0.0F, 1.0F, 1.0F, 0.55F, 1.0F, 1.10F, 1.25F, 0.30F, 1.5F } },
    // hot pink and cyan: magenta shadows, cyan highlights
    { "hot pink and cyan", { true, 0.05F, 1.30F, { 0.92F, 0.92F, 0.92F }, 0.0F, 1.0F, 0.0F, NULL, NULL },
      { { 1.20F, 0.22F, 1.00F }, { 0.28F, 1.10F, 1.30F }, 0.30F, 0.0F, 0.0F, 1.0F, 1.0F, 0.55F, 1.0F, 1.05F, 1.25F, 0.30F, 1.5F } },
    // deep-fried: contrast crushed, sharpened hard, red and yellow
    { "deep fried", { true, 0.25F, 1.80F, { 0.95F, 0.95F, 0.95F }, 0.0F, 1.0F, 0.0F, NULL, NULL },
      { { 1.15F, 0.38F, 0.16F }, { 1.35F, 1.10F, 0.40F }, 2.60F, 0.0F, 0.0F, 1.0F, 1.0F, 0.35F, 1.0F, 1.40F, 1.35F, 0.40F, 1.5F } },
    // acid green night vision: everything green, the fighters the brightest thing in it
    { "acid green night vision", { true, 0.10F, 1.35F, { 1.0F, 1.0F, 1.0F }, 0.0F, 1.0F, 0.0F, NULL, NULL },
      { { 0.10F, 0.50F, 0.14F }, { 0.45F, 1.55F, 0.45F }, 0.70F, 0.0F, 0.0F, 1.0F, 1.0F, 0.90F, 1.0F, 0.50F, 2.00F, 0.90F, 1.5F } },
};

static MlgGrade grade_choice(void)
{
    static s32 g = -1;
    if (g < 0) {
        const char *e = SDL_getenv("SM_MLG_GRADE");
        g = MG_ORANGE_TEAL;
        if (e && *e) {
            if (*e >= '0' && *e <= '3') g = *e - '0';
            else if (!SDL_strncasecmp(e, "pink", 4) || !SDL_strncasecmp(e, "cyan", 4)) g = MG_PINK_CYAN;
            else if (!SDL_strncasecmp(e, "fried", 5) || !SDL_strncasecmp(e, "deep", 4)) g = MG_DEEP_FRIED;
            else if (!SDL_strncasecmp(e, "green", 5) || !SDL_strncasecmp(e, "night", 5) || !SDL_strncasecmp(e, "acid", 4)) g = MG_NIGHT_VISION;
        }
    }
    return (MlgGrade)g;
}

// ---- the plan ------------------------------------------------------------------------------------------------------------------------------------
typedef struct Pick {
    u32 w0;          // the World tick the window starts on (the snapshot's)
    u32 impact;      // the World tick of the impact (w0 + ST_PRE)
    s32 a, v;        // attacker and victim ports; -1 both: every fighter (the orbit)
    f32 dmg;
    bool kill;
    s32 cam;         // the camera preset (0 .. ST_PRESETS - 1; ST_PRESETS: the orbit's)
    s32 arc;         // the orbit's arc (0 .. MLG_NSTILLS - 1)
    s32 snap;        // index into the snapshots
} Pick;

static struct {
    bool planned, built, live;   // live: no log, the frozen final moment
    u32 match, anchor, need_end;
    Pick pick[MLG_NSTILLS];
    s32 nsnap;
    u32 snap_w0[MLG_NSTILLS];
    u8 *snap[MLG_NSTILLS];
    size_t ssz;
    Sim *A, *B, *T;              // the playing pair (B one tick after A) and the builder's scratch
    s32 pair_snap;
    u32 pair_t;
    s32 built_n;                 // snapshots built so far
    s32 ecap;
    const MatchAssets *as;
    bool trace;
    u32 worst_build_us;
    // the frame prepared by pre_frame
    struct {
        bool ok;
        const World *w, *prev;
        f32 alpha, p;            // the pose's alpha and the slow clock's position in sim ticks from the window's start
        CameraPersp cam;
        f32 roll, zoom, contact[3], hgt;
        s32 still;
        MlgCine cine;
    } f;
    MeshImage *white, *marker;
    u32 marker_serial;
    PackPlayer *pack;
    f32 yoff[MLG_NSTILLS];
    bool yoff_ok[MLG_NSTILLS];
} S;

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static f32 clamp01(f32 x) { return x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x; }
static f32 lerpf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

// The slow-motion clock: shot progress u (0..1) -> position in sim ticks (0 .. ST_N). The contact (position ST_PRE) is at MLG_STILL_CONTACT_U exactly; each side
// is an ease that is slowest at the contact (the speed 1 -/+ ST_SLOW_K of the side's mean), so the whole window is in exactly one shot.
static f32 slow_pos(f32 u)
{
    const f32 uc = MLG_STILL_CONTACT_U, pi = 3.14159265F;
    u = clamp01(u);
    if (u < uc) {
        const f32 x = u / uc;
        return (f32)ST_PRE * (x + ST_SLOW_K * sinf(pi * x) / pi);
    }
    const f32 y = (u - uc) / (1.0F - uc);
    return (f32)ST_PRE + (f32)ST_POST * (y - ST_SLOW_K * sinf(pi * y) / pi);
}

// The final blow's World tick: the tick of the world the director hands over (ctx->world, the match at the hit; never the session's own world, which after
// an unpredicted KO is the one after it). It may move a few ticks over the freeze's recorded steps, so a plan holds within ST_ANCHOR_SLACK of it.
#define ST_ANCHOR_SLACK 12u
static u32 hit_anchor(const World *w) { return w->tick; }

typedef struct Cand { u32 impact; u8 a, v; bool kill; f32 dmg, score; } Cand;

static bool far_enough(const Cand *c, const u32 *picked, s32 np, u32 apart)
{
    for (s32 q = 0; q < np; q++) {
        const u32 d = c->impact > picked[q] ? c->impact - picked[q] : picked[q] - c->impact;
        if (d < apart) return false;
    }
    return true;
}

static void free_snaps(void)
{
    for (s32 i = 0; i < MLG_NSTILLS; i++) free(S.snap[i]), S.snap[i] = NULL;
    S.nsnap = 0, S.built_n = 0, S.built = false;
    memset(S.yoff_ok, 0, sizeof S.yoff_ok);
}

static void plan_orbit(u32 from, u32 t_end)
{
    // six windows one after the other, ending at t_end (the exclusion) or as far as the log goes; one arc of the circle each
    u32 f0 = t_end > ST_N * MLG_NSTILLS + 2u ? t_end - ST_N * MLG_NSTILLS : from;
    if (f0 < from) f0 = from;
    for (s32 j = 0; j < MLG_NSTILLS; j++) {
        Pick *p = &S.pick[j];
        memset(p, 0, sizeof *p);
        p->w0 = f0 + (u32)j * ST_N, p->impact = p->w0 + ST_PRE, p->a = p->v = -1, p->cam = ST_PRESETS, p->arc = j, p->snap = j;
        S.snap_w0[j] = p->w0;
    }
    S.nsnap = MLG_NSTILLS;
    S.need_end = f0 + ST_N * MLG_NSTILLS + 1u;
}

static void plan(const FSession *s, const World *w)
{
    free_snaps();
    memset(S.pick, 0, sizeof S.pick);
    S.planned = true, S.match = s->st.match_count, S.anchor = hit_anchor(w), S.live = false, S.pair_snap = -1;
    S.trace = SDL_getenv("SM_MLG_STILLS_TRACE") != NULL;
    const u32 seed = mix32(s->st.seed ^ mix32(s->st.match_count + 0x51u));
    const s32 off = (s32)(seed % ST_PRESETS);
    if (!nightrec_ready(s) || nightrec_assets() != fsession_match_assets(s)) {   // no log: the frozen final moment, from six sides
        S.live = true;
        for (s32 j = 0; j < MLG_NSTILLS; j++) S.pick[j] = (Pick){ S.anchor, S.anchor, -1, -1, 0.0F, false, ST_PRESETS, j, j };
        if (S.trace) SDL_Log("mlg_stills: no match log: the final moment orbited");
        return;
    }
    const u32 t0 = nightrec_t0(), len = nightrec_len();
    const u32 excl = S.anchor > ST_EXCLUDE ? S.anchor - ST_EXCLUDE : 0u;
    NsHit *H = NULL;
    const u32 nh = nightrec_hits(s, &H);
    Cand *C = nh ? malloc(nh * sizeof *C) : NULL;
    u32 nc = 0;
    for (u32 i = 0; C && i < nh; i++) {
        const u32 imp = kf_moment_tick(H[i].before, KF_MOMENT_IMPACT);
        if (imp > excl || imp < t0 + ST_PRE + 4u || imp + ST_POST + 1u >= t0 + len) continue;
        f32 sc = H[i].dmg > 40.0F ? 40.0F : H[i].dmg < 0.0F ? 0.0F : H[i].dmg;
        if (H[i].kill) sc += 40.0F;
        const f32 *pc = nightrec_pct(imp);
        if (pc && H[i].v < SESSION_MAX_PLAYERS) sc += 0.08F * pc[H[i].v];   // a high percent: a heavy launch
        for (u32 j = 0; j < nh; j++) {   // a trade: the victim hits back within a moment
            const u32 tj = kf_moment_tick(H[j].before, KF_MOMENT_IMPACT);
            if (j != i && H[j].a == H[i].v && H[j].v == H[i].a && (tj > imp ? tj - imp : imp - tj) < 24u) sc += 10.0F;
        }
        C[nc++] = (Cand){ imp, H[i].a, H[i].v, H[i].kill, H[i].dmg, sc + 1.0F };
    }
    free(H);
    s32 np = 0;
    Cand pk[MLG_NSTILLS];
    u32 picked[MLG_NSTILLS];
    static const u32 kApart[] = { 180u, 120u, 70u, 36u };
    u8 *taken = nc ? calloc(nc, 1) : NULL;
    for (s32 ap = 0; ap < 4 && taken; ap++) {
        while (np < MLG_NSTILLS) {
            s32 best = -1;
            f32 bs = 0.0F;
            for (u32 i = 0; i < nc; i++) {
                if (taken[i] || !far_enough(&C[i], picked, np, kApart[ap])) continue;
                f32 sc = C[i].score;
                for (s32 q = 0; q < np; q++) {   // variety: not the same attacker, victim or pair again and again
                    if (pk[q].a == C[i].a) sc *= 0.80F;
                    if (pk[q].v == C[i].v) sc *= 0.86F;
                    if (pk[q].a == C[i].a && pk[q].v == C[i].v) sc *= 0.85F;
                }
                if (best < 0 || sc > bs) best = (s32)i, bs = sc;
            }
            if (best < 0) break;
            taken[best] = 1, pk[np] = C[best], pk[np].score = bs, picked[np] = C[best].impact, np++;
        }
    }
    free(taken), free(C);
    if (np == 0 && excl < t0 + 150u) {   // a match with nothing before the exclusion (its fighters may not even be in yet): the frozen final moment, orbited
        S.live = true;
        for (s32 j = 0; j < MLG_NSTILLS; j++) S.pick[j] = (Pick){ S.anchor, S.anchor, -1, -1, 0.0F, false, ST_PRESETS, j, j };
        if (S.trace) SDL_Log("mlg_stills: nothing before the exclusion (%u) in a short match: the final moment orbited", excl);
        return;
    }
    if (np == 0) {
        plan_orbit(t0 + 1u, excl > t0 + 8u ? excl : t0 + 8u);
        if (S.trace) SDL_Log("mlg_stills: no hit before the exclusion (%u): an orbit of the last stretch", excl);
        return;
    }
    // chronological
    for (s32 x = 1; x < np; x++)
        for (s32 y = x; y > 0 && pk[y].impact < pk[y - 1].impact; y--) {
            const Cand t = pk[y];
            pk[y] = pk[y - 1], pk[y - 1] = t;
        }
    // shots per pick: six over np, the extras to the best scores
    s32 shots[MLG_NSTILLS];
    for (s32 i = 0; i < np; i++) shots[i] = MLG_NSTILLS / np;
    for (s32 e = 0; e < MLG_NSTILLS % np; e++) {
        s32 b = -1;
        for (s32 i = 0; i < np; i++)
            if (b < 0 || pk[i].score + (f32)(shots[i] - MLG_NSTILLS / np) * -1e6F > pk[b].score + (f32)(shots[b] - MLG_NSTILLS / np) * -1e6F) b = i;
        shots[b]++;
    }
    s32 j = 0;
    for (s32 i = 0; i < np; i++) {
        S.snap_w0[i] = pk[i].impact - ST_PRE;
        for (s32 r = 0; r < shots[i] && j < MLG_NSTILLS; r++, j++) {
            S.pick[j] = (Pick){ pk[i].impact - ST_PRE, pk[i].impact, pk[i].a, pk[i].v, pk[i].dmg, pk[i].kill, (off + j) % ST_PRESETS, 0, i };
            if (S.trace)
                SDL_Log("mlg_stills: shot %d: P%d on P%d at World tick %u (%.0f%%%s), camera %d, snapshot %d", (int)j + 1, pk[i].a + 1, pk[i].v + 1, pk[i].impact,
                        (double)pk[i].dmg, pk[i].kill ? ", KO" : "", (int)S.pick[j].cam, (int)i);
        }
    }
    S.nsnap = np;
    S.need_end = 0;
    for (s32 i = 0; i < np; i++)
        if (pk[i].impact + ST_POST + 1u > S.need_end) S.need_end = pk[i].impact + ST_POST + 1u;
}

// ---- building: the snapshots, a still a frame ---------------------------------------------------------------------------------------------
static bool sims_up(const FSession *s)
{
    if (S.A && S.B && S.T && S.as == nightrec_assets()) return true;
    free(S.A), free(S.B), free(S.T);
    S.A = calloc(1, sizeof(Sim)), S.B = calloc(1, sizeof(Sim)), S.T = calloc(1, sizeof(Sim));
    S.as = nightrec_assets(), S.ecap = s->sim.entity_cap;
    if (!S.A || !S.B || !S.T || !S.as) return free(S.A), free(S.B), free(S.T), S.A = S.B = S.T = NULL, false;
    sim_init(S.A, S.as, 0, S.ecap), sim_init(S.B, S.as, 0, S.ecap), sim_init(S.T, S.as, 0, S.ecap);
    S.ssz = sim_state_size(S.T);
    S.pair_snap = -1;
    return true;
}

static struct { bool on; u32 w0; s32 idx; } Bd;   // the snapshot being built (a stretch of steps over frames)

static void build_one(const FSession *s)
{
    const s32 k = S.built_n;
    const u32 w0 = S.snap_w0[k];
    if (!Bd.on) {
        u32 ticks[48];
        const s32 n = nightrec_snapshots(ticks, 48);
        u32 bt = 0;
        bool have = false;
        for (s32 i = 0; i < n; i++)
            if (ticks[i] <= w0 && (!have || ticks[i] > bt)) bt = ticks[i], have = true;
        if (!have || !nightrec_sim_at(S.T, bt)) {   // (the log doesn't reach back to it: the window is dropped to a still of what there is)
            S.snap[k] = NULL, S.built_n++;
            return;
        }
        Bd.on = true, Bd.w0 = w0, Bd.idx = k;
    }
    const u64 t_start = SDL_GetTicksNS();   // (a frame's budget in time too: Ultimate's steps cost several times the others')
    for (s32 i = 0; i < ST_BUILD_STEPS && S.T->world.tick < w0; i++) {
        if (!nightrec_step(S.T)) break;
        if (SDL_GetTicksNS() - t_start > 2500000ull) break;
    }
    if (S.T->world.tick >= w0) {
        u8 *b = malloc(S.ssz);
        if (b) sim_save(S.T, b);
        S.snap[k] = b;
        S.built_n++, Bd.on = false;
    }
    (void)s;
}

static void prepare(const MlgShotCtx *c, bool all)
{
    if (!c || !c->s || !c->world) return;
    const FSession *s = c->s;
    const u32 anchor = hit_anchor(c->world);
    const bool log_short = S.planned && !S.live && S.need_end && nightrec_t0() + nightrec_len() < S.need_end;   // a rollback cut the log under the plan
    if (!S.planned || S.match != s->st.match_count || (anchor > S.anchor ? anchor - S.anchor : S.anchor - anchor) > 4u || log_short || (S.live && nightrec_ready(s))) {
        plan(s, c->world);
        Bd.on = false;
    }
    if (S.built) return;
    if (S.live) {
        S.built = true;
        return;
    }
    if (!sims_up(s)) {
        S.live = true, S.built = true;
        return;
    }
    do {
        const u64 t0 = SDL_GetTicksNS();
        if (S.built_n < S.nsnap) build_one(s);
        const u32 us = (u32)((SDL_GetTicksNS() - t0) / 1000u);
        if (us > S.worst_build_us) S.worst_build_us = us;
    } while (all && S.built_n < S.nsnap);
    if (S.built_n >= S.nsnap) {
        S.built = true;
        if (S.trace) SDL_Log("mlg_stills: %d snapshot(s) ready (%.1f MB), the worst frame of building %.2f ms", (int)S.nsnap, (double)((size_t)S.nsnap * S.ssz) / 1048576.0,
                             (double)S.worst_build_us / 1000.0);
    }
}

// The playing pair at A = World tick `ta` (B one after) of snapshot `k`: stepped on from where it is, else loaded from the snapshot.
static bool pair_to(s32 k, u32 ta)
{
    if (k < 0 || k >= S.nsnap || !S.snap[k]) return false;
    if (S.pair_snap == k && S.pair_t == ta) return true;
    if (S.pair_snap == k && S.pair_t + 1u == ta) {
        *S.A = *S.B;
        if (!nightrec_step(S.B)) return S.pair_snap = -1, false;
        S.pair_t = ta;
        return true;
    }
    sim_load(S.A, S.snap[k]);
    while (S.A->world.tick < ta)
        if (!nightrec_step(S.A)) return S.pair_snap = -1, false;
    *S.B = *S.A;
    if (!nightrec_step(S.B)) return S.pair_snap = -1, false;
    S.pair_snap = k, S.pair_t = ta;
    return true;
}

// ---- the cameras ------------------------------------------------------------------------------------------------------------------------------
typedef struct Preset {
    const char *name;
    f32 yaw[2], pitch[2], dist[2], roll[2];   // degrees; the distance in fighter heights; start and end
    f32 slack[2];                              // backed off from the fit by this factor (>= 1), start and end
    f32 fov;                                   // the field of view
} Preset;
// yaw: 0 square on (the games' side view), positive toward the attacker's side; pitch: positive looks down from above
static const Preset kPreset[ST_PRESETS + 1] = {
    { "low hero", { 28, 14 }, { -15, -9 }, { 2.7F, 2.2F }, { -3, -6 }, { 1.06F, 1.00F }, 38 },
    { "high", { -32, -12 }, { 32, 24 }, { 3.1F, 2.7F }, { 0, 2 }, { 1.10F, 1.00F }, 38 },
    { "dutch wide", { 34, 48 }, { 6, 10 }, { 2.9F, 2.4F }, { 9, 12 }, { 1.08F, 1.00F }, 40 },
    { "over the shoulder", { 46, 56 }, { 9, 6 }, { 2.4F, 1.9F }, { 4, 2 }, { 1.04F, 1.00F }, 36 },
    { "on the victim's face", { 42, 32 }, { 5, 2 }, { 1.6F, 1.25F }, { -3, -1 }, { 1.0F, 1.0F }, 34 },
    { "wide orbit", { -55, 55 }, { 12, 18 }, { 3.3F, 3.0F }, { 0, 0 }, { 1.16F, 1.06F }, 40 },
    { "orbit", { 0, 0 }, { 8, 8 }, { 2.9F, 2.9F }, { 0, 0 }, { 1.12F, 1.12F }, 36 },
};

static f32 floor_at(const Stage *st, f32 x, f32 ytop)
{
    f32 best = -1e30F;
    for (s32 l = 0; st && l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            const f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
            if (x < x0 - 0.01F || x > x1 + 0.01F || x1 - x0 < 1e-4F) continue;
            const f32 y = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
            if (y <= ytop + 0.01F && y > best) best = y;
        }
    }
    return best;
}

// A fighter's middle and height in the stage's units: the hurtboxes' extent, never less than its standing collision (a crouch or a tumble must not
// pull the camera in on it).
static bool body(const World *w, s32 port, f32 alpha, Vec3 *c, f32 *h)
{
    const Entity *e = port >= 0 && port < SESSION_MAX_PLAYERS ? player_active_c(w, port) : NULL;
    if (!e || !gameend_body_box(w, (s32)(e - w->entities), alpha, c, h)) return false;
    const f32 k = sm_units_to_stage(world_assets(w), (GameId)e->game, w->rules.xg_size);
    const f32 stand = (e->coll.diamond.top - e->coll.diamond.bottom) * (e->posture.scale > 0.0F ? e->posture.scale : 1.0F) * k;
    if (stand > *h) *h = stand;
    return true;
}

static void project(const f32 view[16], const f32 proj[16], const f32 p[3], f32 *x, f32 *y, f32 *wc)
{
    f32 v[4], o[4];
    for (int r = 0; r < 4; r++) v[r] = view[r] * p[0] + view[4 + r] * p[1] + view[8 + r] * p[2] + view[12 + r];
    for (int r = 0; r < 4; r++) o[r] = proj[r] * v[0] + proj[4 + r] * v[1] + proj[8 + r] * v[2] + proj[12 + r] * v[3];
    *wc = o[3];
    *x = o[3] > 1e-4F ? o[0] / o[3] : 0.0F, *y = o[3] > 1e-4F ? o[1] / o[3] : 0.0F;
}

static f32 stage_scale(const World *w);

// The points a fighter's body is made of for framing (stage units): its box with room above for a hat and to the sides for a weapon or a reach.
static u32 body_points(f32 pts[][3], u32 n, const Vec3 *c, f32 h)
{
    const f32 hw = 0.50F * h, hd = 0.25F * h, top = c->y + 0.5F * h + 0.08F * h, bot = c->y - 0.5F * h;
    for (s32 i = 0; i < 8; i++) {
        pts[n][0] = c->x + ((i & 1) ? hw : -hw), pts[n][1] = (i & 2) ? top : bot, pts[n][2] = c->z + ((i & 4) ? hd : -hd);
        n++;
    }
    return n;
}

static void cam_set(CameraPersp *cam, const f32 tgt[3], f32 yaw_deg, f32 pitch_deg, f32 ysgn, f32 dist, f32 fov, const World *w, f32 floor_y, f32 T)
{
    const f32 d2r = 0.017453292519943295F, cp = cosf(pitch_deg * d2r);
    *cam = (CameraPersp){ 0 };   // (every field: an up vector left as stack garbage made the fit's matrices NaN and pulled the camera into the fighters)
    cam->at = (Vec3){ tgt[0], tgt[1], tgt[2] };
    cam->eye = (Vec3){ tgt[0] + dist * ysgn * sinf(yaw_deg * d2r) * cp, tgt[1] + dist * sinf(pitch_deg * d2r), tgt[2] + dist * cosf(yaw_deg * d2r) * cp };
    if (floor_y > -1e29F && cam->eye.y < floor_y + 0.06F * T) cam->eye.y = floor_y + 0.06F * T;   // never under the floor the fighters stand on
    cam->fovy_deg = fov;
    (void)w;
}

// Project the points through camera `cam`; the extents (NDC x scaled to the picture's own rotation: `roll` radians, `zoom` the crop) and whether all are in front.
static bool extents(const CameraPersp *cam, f32 aspect, const World *w, const f32 pts[][3], u32 n, f32 roll, f32 zoom, f32 *x0, f32 *x1, f32 *y0, f32 *y1)
{
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(cam, aspect, stage_scale(w), view, proj, vp);
    *x0 = *y0 = 1e9F, *x1 = *y1 = -1e9F;
    const f32 cs = cosf(roll), sn = sinf(roll);
    for (u32 i = 0; i < n; i++) {
        f32 x, y, wc;
        project(view, proj, pts[i], &x, &y, &wc);
        if (wc <= 1e-3F) return false;
        const f32 X = x * aspect, Y = y;
        const f32 rx = (cs * X + sn * Y) * zoom / aspect, ry = (-sn * X + cs * Y) * zoom;   // (where the composite puts it: rolled, cropped in)
        *x0 = fminf(*x0, rx), *x1 = fmaxf(*x1, rx), *y0 = fminf(*y0, ry), *y1 = fmaxf(*y1, ry);
    }
    return true;
}

// Both fighters' screen overlap (0 apart .. 1 one inside the other) from a camera yaw, for choosing the side.
static f32 overlap_at(const f32 pa[][3], u32 na, const f32 pb[][3], u32 nb, const f32 tgt[3], f32 yaw, f32 pitch, f32 ysgn, f32 dist, f32 fov, f32 aspect, const World *w, f32 fl, f32 T)
{
    CameraPersp c;
    cam_set(&c, tgt, yaw, pitch, ysgn, dist, fov, w, fl, T);
    f32 a0, a1, b0, b1, y0, y1;
    if (!extents(&c, aspect, w, pa, na, 0.0F, 1.0F, &a0, &a1, &y0, &y1) || !extents(&c, aspect, w, pb, nb, 0.0F, 1.0F, &b0, &b1, &y0, &y1)) return 1.0F;
    const f32 ov = fminf(a1, b1) - fmaxf(a0, b0), wd = fminf(a1 - a0, b1 - b0);
    return ov <= 0.0F ? 0.0F : wd > 1e-4F ? fminf(ov / wd, 1.0F) : 1.0F;
}

// The shot's camera at progress u, seconds `sec` in, on the poses (w, alpha). Fills S.f's camera, roll, the contact point and the fighters' height.
// The framing is fitted by projecting both fighters' bodies (hats and reach included) so their whole heads and feet are in the picture at every frame, then the
// preset's slack backs off from that fit; the side is chosen among a few yaws for the least overlap of the two on screen (once a shot, at its first frame).
static bool make_camera(const Pick *pk, f32 u, f32 sec, const World *w, f32 alpha, f32 aspect)
{
    Vec3 ca = { 0, 0, 0 }, cv = { 0, 0, 0 };
    f32 ha = 0.0F, hv = 0.0F, T;
    f32 mid[3] = { 0, 0, 0 };
    f32 pa[16][3], pv[16][3], pall[64][3];
    u32 na = 0, nv = 0, nall = 0;
    if (pk->a >= 0) {
        const bool has_a = body(w, pk->a, alpha, &ca, &ha), has_v = body(w, pk->v, alpha, &cv, &hv);
        if (!has_a && !has_v) return false;
        if (!has_a) ca = cv, ha = hv;
        if (!has_v) cv = ca, hv = ha;
        mid[0] = (ca.x + cv.x) * 0.5F, mid[1] = (ca.y + cv.y) * 0.5F, mid[2] = (ca.z + cv.z) * 0.5F;
        T = ha > hv ? ha : hv;
        na = body_points(pa, 0, &ca, ha), nv = body_points(pv, 0, &cv, hv);
        for (u32 i = 0; i < na; i++) memcpy(pall[nall++], pa[i], sizeof pa[i]);
        for (u32 i = 0; i < nv; i++) memcpy(pall[nall++], pv[i], sizeof pv[i]);
    } else {   // every fighter
        f32 n = 0.0F, x0 = 1e9F, x1 = -1e9F;
        T = 0.0F;
        for (s32 p = 0; p < SESSION_MAX_PLAYERS && nall + 8 <= 64; p++) {
            Vec3 c;
            f32 h;
            if (!body(w, p, alpha, &c, &h)) continue;
            mid[0] += c.x, mid[1] += c.y, mid[2] += c.z, n += 1.0F;
            x0 = fminf(x0, c.x), x1 = fmaxf(x1, c.x);
            if (h > T) T = h;
            if (n < 2.0F) ca = c, ha = h;
            else if (n < 3.0F) cv = c, hv = h;
            nall = body_points(pall, nall, &c, h);
        }
        if (n < 1.0F) return false;
        mid[0] /= n, mid[1] /= n, mid[2] /= n;
        if (n < 2.0F) cv = ca, hv = ha;
        ca.x = x0, cv.x = x1;
    }
    if (T < 1e-3F) T = 10.0F;
    const Preset *pr = &kPreset[pk->cam];
    const f32 d2r = 0.017453292519943295F, th = tanf(0.5F * pr->fov * d2r);
    f32 yaw = lerpf(pr->yaw[0], pr->yaw[1], u), pitch = lerpf(pr->pitch[0], pr->pitch[1], u), roll = lerpf(pr->roll[0], pr->roll[1], u);
    if (pk->cam == ST_PRESETS) {   // the orbit: arc j of a half circle round them, a little each shot
        const f32 a0 = -80.0F + 160.0F * (f32)pk->arc / (f32)MLG_NSTILLS, a1 = a0 + 160.0F / (f32)MLG_NSTILLS;
        yaw = lerpf(a0, a1, u);
    }
    const f32 side = ca.x >= cv.x ? 1.0F : -1.0F;
    f32 ysgn = pk->a >= 0 ? side : 1.0F;
    if (pk->a >= 0 && pk->cam == 4) {   // the face shot: the camera on the side the victim faces (its face toward the lens)
        const Entity *ve = player_active_c(w, pk->v);
        if (ve) ysgn = ve->posture.facing < 0 ? -1.0F : 1.0F;
    }
    const Stage *st = world_stage(w);
    const f32 fl = floor_at(st, mid[0], mid[1] + T);
    f32 tgt[3] = { mid[0], mid[1], mid[2] };
    const bool face = pk->cam == 4 && pk->a >= 0;
    // a hit from afar (a projectile, a reaching move): frame the victim and the contact, not the long gap to the attacker
    const f32 gx = ca.x - cv.x, gy = ca.y - cv.y, gap = sqrtf(gx * gx + gy * gy);
    const bool afar = pk->a >= 0 && !face && gap > 2.0F * T;
    // the side: a few yaws away from the preset's, the one on which the two are least on top of each other (chosen once, at the shot's first frame)
    const s32 k = S.f.still;
    if (pk->a >= 0 && !face && !afar) {
        if (!S.yoff_ok[k]) {
            static const f32 kOff[] = { 0.0F, 18.0F, -18.0F, 36.0F, -36.0F, 54.0F, -54.0F };
            f32 best = 1e9F;
            for (u32 i = 0; i < SM_ARRAY_COUNT(kOff); i++) {
                const f32 y = yaw + kOff[i];
                if (fabsf(y) > 78.0F) continue;
                const f32 sc = overlap_at(pa, na, pv, nv, tgt, y, pitch, ysgn, 3.0F * T, pr->fov, aspect, w, fl, T) + 0.004F * fabsf(kOff[i]);
                if (sc < best) best = sc, S.yoff[k] = kOff[i];
            }
            S.yoff_ok[k] = true;
        }
        yaw += S.yoff[k];
    }
    yaw += 1.2F * sinf(6.2831853F * u * 1.3F + (f32)pk->arc);   // a breath of hand-held drift
    pitch += 0.8F * sinf(6.2831853F * u * 0.9F + 1.0F);
    const f32 ar = fabsf(roll * d2r), zoom = cosf(ar) + sinf(ar) * aspect;
    const f32 roll_sgn = pk->cam == 2 && (mix32(S.anchor + (u32)pk->arc) & 1u) ? -1.0F : 1.0F;
    const f32 rr = roll * d2r * roll_sgn;
    // the fit
    const f32 *P = &pall[0][0];
    u32 np = nall;
    f32 use_x = 0.90F, use_y = 0.74F;
    if (afar) {
        P = &pv[0][0], np = nv, use_x = 0.80F, use_y = 0.74F;
        tgt[0] = cv.x, tgt[1] = cv.y, tgt[2] = cv.z;
    }
    if (face) {   // the victim alone, whole (its head inside the picture wherever the pose puts it), from the side its face looks to
        P = &pv[0][0], np = nv, use_x = 0.80F, use_y = 0.74F;
        tgt[0] = cv.x, tgt[1] = cv.y, tgt[2] = cv.z;
    }
    f32 dist = lerpf(pr->dist[0], pr->dist[1], u) * T;
    if (face) dist = 1.6F * hv;
    else if (afar) dist = 2.2F * hv;
    for (s32 it = 0; it < 12; it++) {
        CameraPersp c;
        cam_set(&c, tgt, yaw, pitch, ysgn, dist, pr->fov, w, fl, T);
        f32 x0, x1, y0, y1;
        if (!extents(&c, aspect, w, (const f32(*)[3])P, np, rr, zoom, &x0, &x1, &y0, &y1)) {
            dist *= 1.5F;
            continue;
        }
        const f32 cx = 0.5F * (x0 + x1), cy = 0.5F * (y0 + y1);
        f32 sc = fmaxf(0.5F * (x1 - x0) / use_x, 0.5F * (y1 - y0) / use_y);
        sc = sc < 0.6F ? 0.6F : sc > 2.0F ? 2.0F : sc;
        // move the target by the middle's offset (the camera's right and up at that distance), then scale the distance to the fit
        const f32 hh = dist * th, hwid = hh * aspect;
        f32 fx = tgt[0] - c.eye.x, fy = tgt[1] - c.eye.y, fz = tgt[2] - c.eye.z;
        const f32 fl2 = sqrtf(fx * fx + fy * fy + fz * fz);
        fx /= fl2, fy /= fl2, fz /= fl2;
        f32 rx = -fz, ry = 0.0F, rz = fx;   // right = forward x up(0,1,0)
        const f32 rl = sqrtf(rx * rx + rz * rz);
        rx /= rl, rz /= rl;
        const f32 ux = ry * fz - rz * fy, uy = rz * fx - rx * fz, uz = rx * fy - ry * fx;   // up = right x forward
        // (the picture's roll turns the offset: undo it to get the camera's own axes)
        const f32 cs = cosf(rr), sn = sinf(rr), ox = (cs * (cx / zoom * aspect) - sn * (cy / zoom)) / aspect, oy = sn * (cx / zoom * aspect) + cs * (cy / zoom);
        tgt[0] += rx * ox * hwid + ux * oy * hh, tgt[1] += ry * ox * hwid + uy * oy * hh, tgt[2] += rz * ox * hwid + uz * oy * hh;
        dist *= sc;
    }
    // the preset's slack: back off from the fit (never in from it), the push of the shot
    dist *= lerpf(pr->slack[0], pr->slack[1], u);
    CameraPersp *cam = &S.f.cam;
    cam_set(cam, tgt, yaw, pitch, ysgn, dist, pr->fov, w, fl, T);
    // the cut's zoom punch: in tight, settling back over ten ticks
    const f32 punch = 1.0F - clamp01(sec * 60.0F / 10.0F);
    cam->fovy_deg = pr->fov * (1.0F - 0.16F * punch * punch);
    S.f.roll = rr;
    S.f.hgt = T;
    if (S.trace && SDL_getenv("SM_MLG_STILLS_TRACE")[0] == '2') {   // (the fit's result: the share of the picture the bodies take)
        f32 x0, x1, y0, y1;
        if (extents(cam, aspect, w, (const f32(*)[3])P, np, rr, zoom, &x0, &x1, &y0, &y1))
            SDL_Log("mlg_stills: fit still %d: x %.2f..%.2f y %.2f..%.2f (picture -1..1) dist %.1f T %.1f slack %.2f", (int)k + 1, (double)x0, (double)x1, (double)y0, (double)y1, (double)dist, (double)T,
                    (double)lerpf(pr->slack[0], pr->slack[1], u));
    }
    // the contact: toward the attacker from the victim's middle
    if (pk->a >= 0) {
        const f32 f = gap > 1e-3F ? fminf(0.35F, 0.45F * hv / gap) : 0.35F;   // (toward the attacker, but never off the victim's body)
        S.f.contact[0] = cv.x + (ca.x - cv.x) * f, S.f.contact[1] = cv.y + (ca.y - cv.y) * f, S.f.contact[2] = cv.z + (ca.z - cv.z) * f;
    }
    else S.f.contact[0] = mid[0], S.f.contact[1] = mid[1], S.f.contact[2] = mid[2];
    return true;
}

// ---- the module ---------------------------------------------------------------------------------------------------------------------------------
static void module_prepare(const MlgShotCtx *c) { prepare(c, false); }

static void module_pre_frame(const MlgShotCtx *c)
{
    S.f.ok = false;
    if (!c || !c->s || !c->world || c->cine.shot != MLG_STILLS) return;
    if (!S.planned || !S.built || S.match != c->s->st.match_count) prepare(c, true);   // (a seek into the stills, or no freeze: built here at once)
    else prepare(c, false);
    if (!S.built) return;
    const s32 k = c->cine.still < 0 ? 0 : c->cine.still >= MLG_NSTILLS ? MLG_NSTILLS - 1 : c->cine.still;
    const Pick *pk = &S.pick[k];
    const World *wa, *wb;
    f32 alpha = 1.0F, p = (f32)ST_PRE;
    if (S.live || !S.snap[pk->snap]) {   // the frozen moment itself
        wa = c->before ? c->before : c->world, wb = c->world;
    } else {
        p = slow_pos(c->cine.u);
        u32 t = (u32)p;
        if (t >= ST_N) t = ST_N - 1u;
        alpha = p - (f32)t;
        if (!pair_to(pk->snap, S.snap_w0[pk->snap] + t)) return;
        wa = &S.A->world, wb = &S.B->world;
    }
    S.f.w = wb, S.f.prev = wa, S.f.alpha = alpha, S.f.p = p, S.f.still = k, S.f.cine = c->cine;
    if (!make_camera(pk, c->cine.u, c->cine.sec, wb, alpha, c->aspect)) return;
    S.f.ok = true;
    if (S.trace && (c->cine.sec * 60.0F < 1.0F || SDL_getenv("SM_MLG_STILLS_TRACE")[0] == '2'))
        SDL_Log("mlg_stills: still %d (%s) u %.2f pos %.2f ticks, T %.1f, eye (%.1f %.1f %.1f) at (%.1f %.1f %.1f) roll %.1f", (int)k + 1, kPreset[pk->cam].name, (double)c->cine.u,
                (double)p, (double)S.f.hgt, (double)S.f.cam.eye.x, (double)S.f.cam.eye.y, (double)S.f.cam.eye.z, (double)S.f.cam.at.x, (double)S.f.cam.at.y, (double)S.f.cam.at.z,
                (double)(S.f.roll * 57.29578F));
}

static bool white_up(void)
{
    if (S.white) return true;
    u8 px[4] = { 255, 255, 255, 255 };
    RmImage im = { 1, 1, px };
    S.white = mesh_image_upload(&im, false, false);
    return S.white != NULL;
}

static Tri2dVert tv(f32 x, f32 y, f32 r, f32 g, f32 b, f32 a) { return (Tri2dVert){ x, y, 0.5F, 0.5F, { r, g, b, a }, { 0, 0, 0, 0 } }; }

// The impact's burst at clip (cx, cy): a core and spikes, aging on the slow-motion clock (pa: sim ticks since the contact), `size` in clip heights.
static void spark_burst(const Pick *pk, f32 pa, f32 cx, f32 cy, f32 size, f32 aspect)
{
    if (pa < 0.0F || pa > (f32)ST_POST || !white_up()) return;
    Tri2dVert v[256];
    u32 n = 0;
    const f32 life = 1.0F - pa / (f32)ST_POST, grow = 1.0F - expf(-pa * 1.5F - 0.4F);
    const f32 big = 0.55F + 0.45F * clamp01(pk->dmg / 30.0F) + (pk->kill ? 0.25F : 0.0F);
    const f32 al = life * life;
    const u32 h = mix32(pk->impact * 0x9E3779B1u + 7u);
    const f32 R = size * big * (0.35F + 0.65F * grow);
    const s32 nsp = 11;
    for (s32 i = 0; i < nsp && n + 6 <= 256; i++) {   // spikes: thin triangles from the core, lengths varying, tips fading
        const f32 a = ((f32)i / (f32)nsp + (f32)(h & 255u) / 255.0F / (f32)nsp) * 6.2831853F;
        const f32 len = R * (0.65F + 0.55F * (f32)((h >> (i % 24)) & 3u) / 3.0F) * (i & 1 ? 1.0F : 1.45F);
        const f32 wd = 0.045F + 0.02F * (f32)(i & 1);
        const f32 a0 = a - wd, a1 = a + wd, r0 = R * 0.12F;
        v[n++] = tv(cx + cosf(a0) * r0 / aspect, cy + sinf(a0) * r0, 1.0F, 0.95F, 0.7F, al);
        v[n++] = tv(cx + cosf(a1) * r0 / aspect, cy + sinf(a1) * r0, 1.0F, 0.95F, 0.7F, al);
        v[n++] = tv(cx + cosf(a) * len / aspect, cy + sinf(a) * len, 1.0F, 0.55F, 0.15F, 0.0F);
    }
    const s32 seg = 14;
    for (s32 i = 0; i < seg && n + 3 <= 256; i++) {   // the core: a soft white disc, hot in the middle
        const f32 a0 = (f32)i / (f32)seg * 6.2831853F, a1 = (f32)(i + 1) / (f32)seg * 6.2831853F, r = R * 0.55F * (0.7F + 0.3F * life);
        v[n++] = tv(cx, cy, 1.0F, 1.0F, 0.9F, al);
        v[n++] = tv(cx + cosf(a0) * r / aspect, cy + sinf(a0) * r, 1.0F, 0.7F, 0.25F, 0.0F);
        v[n++] = tv(cx + cosf(a1) * r / aspect, cy + sinf(a1) * r, 1.0F, 0.7F, 0.25F, 0.0F);
    }
    tri2d_draw(S.white, v, n, TRI2D_ADD);
}

// The sound pack's hit marker (hitmark.h draws it for the live match; the shot draws it itself at the contact, on the slow clock): its picture at the contact
// point, popped in on the contact, held through a few slow ticks, gone with a small kick. Only when the pack has one.
void mlg_stills_set_pack(PackPlayer *pp) { S.pack = pp; }

static bool marker_up(void)
{
    const u8 *px;
    u32 w, h, ser;
    if (!S.pack || !packplay_marker_image(S.pack, &px, &w, &h, &ser)) return false;
    if (S.marker && S.marker_serial == ser) return true;
    if (S.marker) mesh_image_destroy(S.marker), S.marker = NULL;
    RmImage im = { (s32)w, (s32)h, (u8 *)px };
    S.marker = mesh_image_upload(&im, false, false), S.marker_serial = ser;
    return S.marker != NULL;
}

static void marker_draw(const Pick *pk, f32 pa, f32 cx, f32 cy, f32 aspect)
{
    if (pa < 0.0F || pa > 3.2F || !marker_up()) return;
    const f32 big = 0.6F + 0.4F * clamp01(pk->dmg / 30.0F) + (pk->kill ? 0.3F : 0.0F);
    const f32 kick = pa < 2.4F ? 1.0F : 1.0F + (pa - 2.4F) * 0.5F, al = pa < 2.4F ? 1.0F : clamp01(1.0F - (pa - 2.4F) / 0.8F);
    const f32 hh = 0.15F * big * kick, hw = hh / aspect;
    Tri2dVert v[6] = { { cx - hw, cy - hh, 0, 1, { 1, 1, 1, al }, { 0, 0, 0, 0 } }, { cx + hw, cy - hh, 1, 1, { 1, 1, 1, al }, { 0, 0, 0, 0 } },
                       { cx + hw, cy + hh, 1, 0, { 1, 1, 1, al }, { 0, 0, 0, 0 } }, { cx - hw, cy - hh, 0, 1, { 1, 1, 1, al }, { 0, 0, 0, 0 } },
                       { cx + hw, cy + hh, 1, 0, { 1, 1, 1, al }, { 0, 0, 0, 0 } }, { cx - hw, cy + hh, 0, 0, { 1, 1, 1, al }, { 0, 0, 0, 0 } } };
    tri2d_draw(S.marker, v, 6, TRI2D_ALPHA);
}

// Called during the FREEZE inside the frame's open pass: the tri2d pipelines (alpha and additive) and the images the stills use are made now, drawn invisibly,
// so the first still's cut is not the first frame they exist in.
void mlg_stills_warm(void)
{
    if (!white_up()) return;
    marker_up();
    Tri2dVert v[3] = { tv(-2, -2, 0, 0, 0, 0), tv(-1.9F, -2, 0, 0, 0, 0), tv(-2, -1.9F, 0, 0, 0, 0) };
    tri2d_draw(S.white, v, 3, TRI2D_ALPHA);
    tri2d_draw(S.white, v, 3, TRI2D_ADD);
    if (S.marker) tri2d_draw(S.marker, v, 3, TRI2D_ALPHA);
}

static void bars(f32 frac)
{
    if (!white_up()) return;
    Tri2dVert v[12];
    const f32 y = 1.0F - 2.0F * frac;
    f32 yy[2][2] = { { y, 1.0F }, { -1.0F, -y } };
    u32 n = 0;
    for (int b = 0; b < 2; b++) {
        const f32 a = yy[b][0], c = yy[b][1];
        v[n++] = tv(-1, a, 0, 0, 0, 1), v[n++] = tv(1, a, 0, 0, 0, 1), v[n++] = tv(1, c, 0, 0, 0, 1);
        v[n++] = tv(-1, a, 0, 0, 0, 1), v[n++] = tv(1, c, 0, 0, 0, 1), v[n++] = tv(-1, c, 0, 0, 0, 1);
    }
    tri2d_draw(S.white, v, n, TRI2D_ALPHA);
}

// The stills' grade for the shots that carry it on (app/mlg_trick.c: FALL .. SCOPE draw in the same look, no break at any cut): the chosen look, at the
// cut's flash `flash` (0: none) and chromatic split `split`; the camera's roll is the shot's own, so the grade's is left at none.
void mlg_stills_grade(f32 aspect, f32 flash, f32 split, PostGrade *g, PostGradeX *x)
{
    const MlgGrade gi = grade_choice();
    *g = kGrade[gi].g, *x = kGrade[gi].x;
    g->flash = flash;
    g->bloom = postfx_bloom_wanted(true) ? 1.0F : 0.0F;
    x->split = split, x->roll = 0.0F, x->aspect = aspect, x->zoom = 1.0F;
}

static f32 stage_scale(const World *w)
{
    const MatchAssets *as = world_assets(w);
    const GameModule *g = as && as->stage_game ? as->games[as->stage_game] : NULL;
    return g ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
}

static bool module_draw(const MlgShotCtx *c)
{
    if (!S.f.ok || !c->w || !c->h || !c->models) return false;
    const FSession *s = c->s;
    const f32 aspect = (f32)c->w / (f32)c->h;
    const MlgGrade gi = grade_choice();
    const MlgCine *cn = &S.f.cine;
    const Pick *pk = &S.pick[S.f.still];
    // the grade: the look's, the cut's flash (two ticks) and chromatic split
    PostGrade g = kGrade[gi].g;
    PostGradeX x = kGrade[gi].x;
    const f32 tk = cn->sec * 60.0F;
    g.flash = tk < 1.0F ? 0.85F : tk < 2.0F ? 0.40F : 0.0F;
    g.bloom = postfx_bloom_wanted(true) ? 1.0F : 0.0F;
    x.split = 0.020F * (1.0F - clamp01(tk / 9.0F)) * (1.0F - clamp01(tk / 9.0F));
    const f32 ar = fabsf(S.f.roll);
    x.roll = S.f.roll, x.aspect = aspect, x.zoom = cosf(ar) + sinf(ar) * aspect;
    postfx_set_grade(&g), postfx_set_grade_x(&x);
    const bool scene = postfx_scene_begin(c->w, c->h, 0.055F, 0.06F, 0.085F);
    // the background and the stage's silhouette, from the shot's camera
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(&S.f.cam, aspect, stage_scale(S.f.w), view, proj, vp);
    const char *bd = themebd_id("mlg");
    if (bd) themebd_draw(bd, (f64)cn->song, c->w, c->h);
    stagemod_silhouette_draw(S.f.w, NULL, stage_scale(S.f.w), vp, (Vec2){ 0, 0 }, (Vec2){ 1, 1 });
    // the fighters, the pose between two ticks of the replay
    models_set_stage_hidden(c->models, true);
    mesh_set_suppress(true);   // (the scene's draws start with the stage suppressed, as models_draw_match's do; the fighters lift it)
    models_set_hdr(scene && postfx_hdr_active());
    models_draw_scene_world(c->models, s, S.f.w, S.f.prev, S.f.alpha, &S.f.cam, aspect, c->w, c->h, 0);
    models_set_hdr(false);
    models_set_stage_hidden(c->models, false);
    mesh_set_suppress(false);
    // the impact's burst on the slow clock
    {
        f32 px, py, pw, ux, uy, uw2, lx, ly, lw;
        f32 cpos[3] = { S.f.contact[0], S.f.contact[1], S.f.contact[2] }, up[3] = { cpos[0], cpos[1] + 0.5F * S.f.hgt, cpos[2] }, dn[3] = { cpos[0], cpos[1] - 0.5F * S.f.hgt, cpos[2] };
        project(view, proj, cpos, &px, &py, &pw), project(view, proj, up, &ux, &uy, &uw2), project(view, proj, dn, &lx, &ly, &lw);
        const f32 size = fabsf(uy - ly) * 0.9F;
        if (pw > 0.0F && !S.live) spark_burst(pk, S.f.p - (f32)ST_PRE, px, py, size, aspect), marker_draw(pk, S.f.p - (f32)ST_PRE + 0.4F, px, py, aspect);
    }
    if (scene) postfx_scene_end(c->w, c->h);
    postfx_set_grade(NULL), postfx_set_grade_x(NULL);
    bars(0.075F);
    return true;
}

static void module_release(void)
{
    free_snaps();
    if (S.marker) mesh_image_destroy(S.marker), S.marker = NULL;
    free(S.A), free(S.B), free(S.T);
    S.A = S.B = S.T = NULL, S.as = NULL, S.pair_snap = -1;
    S.planned = false, S.f.ok = false, Bd.on = false;
    postfx_set_grade(NULL), postfx_set_grade_x(NULL);
}

const MlgShotModule mlg_stills_module = { "stills", module_pre_frame, module_draw, module_release, module_prepare };
