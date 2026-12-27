// mlgdirector.c — see mlgdirector.h.
#include "mlgdirector.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "gameend.h"
#include "mesh.h"
#include "models.h"
#include "mlg_hype.h"
#include "killframe.h"
#include "nightrec.h"
#include "nightscene.h"
#include "sm_player.h"
#include "uidl.h"

// ---- the shots' modules: one line each when its file lands (research/ui/mlg_theme.md) ----
#include "mlg_stills.h"
extern const MlgShotModule mlg_trick_module;   // app/mlg_trick.c: FALL .. NOSCOPE, one module so nothing is released between them
void mlg_trick_prewarm(const MlgShotCtx *c);   // (what its shots need, made in the shots before it)
static const MlgShotModule *mlgdir_modules(MlgShot shot)
{
    switch (shot) {
        case MLG_FALL: case MLG_RUN: case MLG_RUNUP: case MLG_SPIN: case MLG_POV: case MLG_NOSCOPE: return &mlg_trick_module;
        case MLG_STILLS: return &mlg_stills_module;
        default: return NULL;
    }
}

// ---- the look (the tunables) ----
#define FREEZE_GRADE_S 1.5F      // the colour drains over this
#define GRADE_SAT 0.06F          // what is left of the saturation
#define GRADE_CONTRAST 1.28F
#define GRADE_TINT_R 0.86F       // the cold tint
#define GRADE_TINT_G 0.95F
#define GRADE_TINT_B 1.10F
#define CAM_IN_S 4.5F            // the freeze's camera move, FREEZE's whole length
#define CAM_YAW_DEG 12.0F        // round to the right
#define CAM_PITCH_DEG 6.0F       // and up
#define CAM_DOLLY 0.30F          // closer by this much of the distance
#define CAM_CREEP 0.015F         // RETURN: more of the move a second
#define HYPE_EXIT_S 0.17F        // RETURN: the replay's overlays cleared over its first this many seconds (mlgdir_hype)
#define RESUME_GRADE_TICKS 6.0F
#define RESUME_CAM_TICKS 20.0F
#define RESUME_FLASH 0.30F
#define RUMBLE_S 1.5F
#define RUMBLE_POS 0.045F        // of the focus distance
#define RUMBLE_ROT_DEG 4.0F

// MLG_REPLAY's sections (replay_plan): the victor's moments, else the final blow again.
#define RP_MAX 3
enum { RP_KO = MLG_HYPE_KO, RP_COMBO = MLG_HYPE_COMBO, RP_HIT = MLG_HYPE_HIT, RP_FINAL = MLG_HYPE_FINAL };
typedef struct RpSec {
    Sim *init;              // the footage's first World (built by replay_build, a section a frame)
    u32 hit;                // the hit's World tick (its impact)
    u32 lead, tail;         // World ticks of footage before the hit and after it
    u32 lead_lo, lead_hi;   // the lead's bounds (the kill move's age at the hit picks it)
    f32 t_cut, t_hit, t_end;   // song seconds: the cut in, the hit, the cut out
    s8 a, v;                // the attacker's and victim's ports (RP_FINAL: -1, the close-up's entities)
    u8 kind, nhits;         // RP_*; the victor's hits in its cluster
    bool best, built, ok;   // best: the most impressive of them (the quickscope); ok: built and playable
    f32 dmg, rank;
} RpSec;
static struct {
    Sim *old, *cur;           // the world before the last step and as of it (the freeze's pose across a gap)
    u32 cur_tick, match;
    bool have_cur, have_old;
    MlgShot shot;             // the shot the modules last drew (their release)
    const MlgShotModule *mod;
    const MlgShotModule *prepared;   // the module whose prepare ran in the FREEZE (its release frees that if the cinematic is dropped before its shot)
    MeshTarget *fpos, *spos;  // the rim lights' targets (fighters' and stage's eye positions; RIM_W x RIM_H)
    bool rim_ok, cam_ok;
    CameraPersp cam;          // the camera of the last frame drawn
    f32 sc, aspect;           // its unit scale, and the frame's aspect
    Vec2 cc, ch;              // the frame's stage window (the games' stage draws place the world by it)
    // the rewind (ui/mlgcine.h "the rewind"): the match's copy at the hit (rw_hit_sim, from the log), which D.cur / D.old step from as the cinematic's worlds;
    // and the freeze's pictures, the KO's own World slowed: a copy of the session's at the KO stepped with neutral pads (D.ko, D.ko_old the one before)
    Sim *rw_hit_sim, *ko, *ko_old;
    bool rw_hit_ok, rw_failed, ko_ok;
    u32 rw_match, rw_hit;
    s32 rw_stage;             // which world D.cur holds: -1 none yet, 0 the KO's own (no log), 1 the copy from the hit
    u32 rw_pos;               // the copy's ticks past the hit
    u32 ko_pos;               // the KO copy's records
    u32 fbw, fbh;             // its size (the mesh viewport is put back to it after the captures: a game's stage draw keeps the state it finds)
    // MLG_REPLAY (replay_*): the victor's moments (or the final blow again), each section's first World built from the match log (rp_sec[].init); rp_cur / rp_old the
    // two the frame is drawn between (rp_cur at the section rp_on's first tick + rp_pos)
    RpSec rp_sec[RP_MAX];
    s32 rp_n, rp_on, rp_a, rp_v;   // the sections planned; the one rp_cur holds (-1 none); its attacker and victim (entities of rp_cur's World, -1 none)
    Sim *rp_cur, *rp_old, *rp_tmp;
    bool rp_ok, rp_planned;
    u32 rp_match, rp_pos;
    f32 rp_alpha;
} D;
#define RIM_W 1280u
#define RIM_H 720u

static f32 clamp01(f32 x) { return x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x; }
static f32 smooth(f32 x) { x = clamp01(x); return x * x * (3.0F - 2.0F * x); }

// The two places the director reads the match from (the REWIND work replaces them): the World the cinematic's pictures are of (today the session's), the
// copies of it as of the last step and the one before, and the cinematic's tick (0 at the hit's step).
static const World *match_world(const FSession *s) { return &s->sim.world; }
static bool rw_of(const FSession *s) { return s->st.closeup_rw != 0; }
// The cinematic's own tick (0 on the hit's step; a rewind's on the KO's).
static u32 cine_tick(const FSession *s) { return s->st.closeup - 1u; }

static bool cine_on(const FSession *s)
{
    return s && s->st.phase == SESSION_MATCH && !s->st.timer && s->st.closeup && s->st.closeup_kind == VTC_MLG;
}

// The buffers hold this match's worlds (their assets pointer is the match's: a copy from another match is never drawn or measured).
static const World *cur_world(void) { return &D.cur->world; }
static const World *old_world(void) { return &D.old->world; }
// A rewind's hold: the sim stands at the KO and the pictures are of its copy (or of the KO's own World when the match has no log).
static bool rw_hold(const FSession *s) { return cine_on(s) && s->st.closeup_rw && s->st.closeup <= s->st.closeup_rw; }
static bool fresh(const FSession *s) { return D.have_cur && D.have_old && D.match == s->st.match_count && D.cur->assets == s->sim.assets; }

static void drop(void)
{
    D.have_cur = D.have_old = D.cam_ok = false;
    if (D.mod && D.mod->release) D.mod->release();
    if (D.prepared && D.prepared != D.mod && D.prepared->release) D.prepared->release();
    D.mod = NULL, D.prepared = NULL, D.shot = MLG_NONE;
    free(D.rw_hit_sim), free(D.ko), free(D.ko_old), D.rw_hit_sim = D.ko = D.ko_old = NULL;
    D.rw_hit_ok = D.rw_failed = D.ko_ok = false, D.rw_stage = -1, D.rw_pos = D.ko_pos = 0;
    for (s32 j = 0; j < RP_MAX; j++) free(D.rp_sec[j].init);
    memset(D.rp_sec, 0, sizeof D.rp_sec);
    D.rp_ok = D.rp_planned = false, D.rp_n = 0, D.rp_on = -1;
}

bool mlgdir_ko_point(const FSession *s, f32 *x, f32 *y);

// The rewind's pictures (ui/mlgcine.h "the rewind"). The freeze is the KO's own World, slowed as a predicted freeze is: a copy of the session's (which
// holds at the KO) stepped MLG_KO_SLOW's records over it with neutral pads, silently (no events: no sounds or effects), into D.ko; the same on every peer
// and after any seek (rebuilt from the KO when the tick moves back). The pictures from the first cut on (the shots' modules, the pause, the resume's launch) are
// the match from the hit: a copy built from the log on the first frame (nightrec_sim_at) and stepped as mlgcine_replayed says into D.cur / D.old, which the
// shots' modules are given throughout (the stills plan their moments from it over the freeze). A machine with no log (or a log that does not reach back)
// keeps the KO's own World after the freeze: the timing is the same, the pictures are only the aftermath's.
static void observe_rewind(const FSession *s)
{
    const World *w = &s->sim.world;
    const u32 ct = s->st.closeup - 1u, hit = s->st.closeup_hit, d = w->tick > hit ? w->tick - hit : 0u;
    if (D.rw_match != s->st.match_count || D.rw_hit != hit || !D.have_cur || D.match != s->st.match_count) {   // (a new rewind, or a seek from outside it)
        D.rw_hit_ok = D.rw_failed = D.ko_ok = false, D.rw_stage = -1, D.rw_pos = D.ko_pos = 0;
        D.rw_match = s->st.match_count, D.rw_hit = hit;
    }
    // the KO's own World, slowed (the freeze; held at its last record after it)
    if (!D.ko) D.ko = calloc(1, sizeof(Sim)), D.ko_old = calloc(1, sizeof(Sim));
    if (D.ko && D.ko_old) {
        u32 target = 0;
        for (u32 k = 1; k <= ct && k < mlgcine_start(MLG_STILLS); k++) target += mlgcine_steps(k, MLG_KO_SLOW);
        if (!D.ko_ok || D.ko_pos > target || D.ko->world.tick != w->tick + D.ko_pos || D.ko->assets != s->sim.assets) {
            *D.ko = s->sim;
            D.ko->events = (SimEventSink){ NULL, NULL }, D.ko->oracle = NULL, D.ko->phase = NULL;   // (a picture: nothing it does is heard or drawn as an effect)
            *D.ko_old = *D.ko, D.ko_pos = 0, D.ko_ok = true;
        }
        while (D.ko_pos < target) {
            SmPad pads[SESSION_MAX_PLAYERS];
            memset(pads, 0, sizeof pads);
            *D.ko_old = *D.ko;
            sim_step_pads(D.ko, pads, SESSION_MAX_PLAYERS);
            D.ko_pos++;
        }
    }
    // the copy from the hit
    const bool log = nightrec_ready(s) && !getenv("SM_MLG_NOLOG");   // ($SM_MLG_NOLOG=1: a machine with no log, for the tests of that path)
    if (!D.rw_failed && !D.rw_hit_ok && d > 0u && log) {
        if (!D.rw_hit_sim) D.rw_hit_sim = calloc(1, sizeof(Sim));
        if (!D.rw_hit_sim || !nightrec_sim_at(D.rw_hit_sim, hit)) D.rw_failed = true;
        else D.rw_hit_ok = true;
    } else if (!log || d == 0u) {
        D.rw_failed = true;
    }
    if (D.rw_failed || !D.rw_hit_ok) {   // the KO's own World, frozen: a copy of the session's at each change
        if (D.rw_stage != 0 || !D.have_cur) *D.cur = s->sim, *D.old = s->sim;
        D.rw_stage = 0;
    } else {
        const u32 target = mlgcine_replayed(ct, s->st.closeup_stop, d);
        if (D.rw_stage != 1 || D.rw_pos > target) *D.cur = *D.rw_hit_sim, *D.old = *D.cur, D.rw_pos = 0;
        D.rw_stage = 1;
        while (D.rw_pos < target) {
            *D.old = *D.cur;
            if (!nightrec_step(D.cur)) break;
            D.rw_pos++;
        }
    }
    D.cur_tick = D.cur->world.tick, D.match = s->st.match_count, D.have_cur = D.have_old = true;
}

// A rewind's freeze: its pictures are the KO's copy (D.ko), not the cinematic's worlds.
static bool rw_ko(const FSession *s) { return rw_hold(s) && D.ko_ok && D.rw_match == s->st.match_count && s->st.closeup - 1u < mlgcine_start(MLG_STILLS); }
// The worlds a LIVE frame is drawn between: the KO's copy in a rewind's freeze, else the cinematic's.
static const World *pic_world(const FSession *s) { return rw_ko(s) ? &D.ko->world : cur_world(); }
static const World *pic_old(const FSession *s) { return rw_ko(s) ? &D.ko_old->world : old_world(); }

// ---- MLG_REPLAY: the victor's moments (ui/mlgcine.h; research/ui/mlg_theme.md "The replay") ----
// Up to RP_MAX moments of the match where the winner (the final blow's attacker) dealt damage or took a stock: never the final blow nor anything within
// RP_EXCLUDE ticks before it, the moments RP_APART apart. The night screen's scene picker chooses them (nightscene_choose over the victor's own hits from
// the match log: each hit scored over the cluster round it, its damage, a flurry, a KO; spaced apart); they are ranked a KO first, then the cluster's damage,
// and played in rising order, the best last, just before the pause (the quickscope: its sound and a scope's reticle on the victim). Each is cut in on a beat,
// lands its hit on a beat and cuts out on one; its footage (the log stepped from the nearest snapshot, nightrec_sim_at) eases into slow motion at the hit and
// speeds up after it. Fewer than three: those there are, stretched over the same time. None (a victor who never hit before it, a short match, no victor):
// the final blow again, as it was before (RP_FINAL: from just before the kill move, landing on MLG_REPLAY_HIT, creeping to the pause's own tick).
// No log (a late spectator): the frozen World stands in. Presentation only: the plan derives from the confirmed log and the close-up, the same on every peer.
#define RP_LEAD_MIN 50u     // RP_FINAL: World ticks before the hit the footage starts at least (the kill move's start when it is longer, up to RP_LEAD_MAX)
#define RP_LEAD_MAX 100u
#define RP_LEAD_PAD 24u     // before the kill move's first frame
#define RP_AFTER_GO 240u    // ... and never from before this many ticks into the log (the countdown's sign), unless that leaves less than RP_LEAD_LEAST
#define RP_LEAD_LEAST 20u
#define RP_EXCLUDE 180u     // a moment's hit at least this many World ticks (3 s) before the final blow's
#define RP_APART 120u       // the moments' hits at least this far apart (2 s)
#define RP_TAIL_MAX 150u    // a moment's footage after its hit at most (the log must reach its end)
#define RP_CL_BEFORE 90u    // a moment's cluster (its rank, its kind): the victor's hits this long before it and RP_CL_AFTER after (nightscene_choose's)
#define RP_CL_AFTER 30u
static bool replay_on(const FSession *s, u32 c) { return cine_on(s) && c >= mlgcine_start(MLG_REPLAY) && c < mlgcine_start(MLG_RETURN); }
static f32 song_of(u32 c) { return MLG_SONG_AT + (f32)c / 60.0F; }
static f32 rp_beat(f32 k) { return mlgcine_beat(MLG_NBEATS) + k * MLG_BEAT_PERIOD; }   // (the beat grid after the shot: the replay's cut is two beats on)

// Section j of n: its cut, hit and end (song seconds). The replay's 12.4 beats (45.65 .. 50.00 s) in n parts: three of four beats, the hit two beats in
// (46.35, 47.75, 49.16 s); two of six, three in; one of all of it, the hit eight in (MLG_REPLAY_HIT, as the final blow's was).
static void sec_times(s32 n, s32 j, RpSec *r)
{
    static const f32 kPer[RP_MAX + 1] = { 0.0F, 12.0F, 6.0F, 4.0F }, kLead[RP_MAX + 1] = { 0.0F, 8.0F, 3.0F, 2.0F };
    r->t_cut = j == 0 ? song_of(mlgcine_start(MLG_REPLAY)) : rp_beat(2.0F + (f32)j * kPer[n]);
    r->t_hit = rp_beat(2.0F + (f32)j * kPer[n] + kLead[n]);
    r->t_end = j == n - 1 ? song_of(mlgcine_start(MLG_RETURN)) : rp_beat(2.0F + (f32)(j + 1) * kPer[n]);
    const f32 dl = (r->t_hit - r->t_cut) * 60.0F, dt = (r->t_end - r->t_hit) * 60.0F;
    if (r->kind == RP_FINAL) {
        r->lead_lo = RP_LEAD_MIN, r->lead_hi = RP_LEAD_MAX;
        return;
    }
    // a moment's footage: the lead 0.75 .. 1.6 times its time on screen (the kill move's age picks it), no more than the final blow's; the tail a little over
    // its time (a KO's half again: the launch carried off)
    r->lead_lo = (u32)(dl * 0.75F), r->lead_hi = (u32)(dl * 1.6F);
    if (r->lead_lo > RP_LEAD_MIN) r->lead_lo = RP_LEAD_MIN;
    if (r->lead_hi > RP_LEAD_MAX) r->lead_hi = RP_LEAD_MAX;
    r->tail = (u32)(dt * (r->kind == RP_KO ? 1.5F : 1.1F));
    if (r->tail > RP_TAIL_MAX) r->tail = RP_TAIL_MAX;
}

// The final blow's World tick: a rewind's closeup_hit; a predicted one's the session's World less the stop's records the freeze spent (it holds there from
// the first cut to the resume).
static u32 rp_final_hit(const FSession *s)
{
    const u32 f = mlgcine_freeze_records(s->st.closeup_stop);
    return rw_of(s) ? s->st.closeup_hit : (s->sim.world.tick > f ? s->sim.world.tick - f : 0u);
}

// The victor's moments into D.rp_sec (see above); how many.
static s32 moments_choose(const FSession *s, u32 hit, s32 victor)
{
    NsHit *H = NULL;
    const u32 nh = nightrec_hits(s, &H), t0 = nightrec_t0(), t_end = t0 + nightrec_len();
    NsHit *F = nh ? malloc(nh * sizeof *F) : NULL;
    u32 nf = 0;
    for (u32 i = 0; F && i < nh; i++) {
        const u32 imp = kf_moment_tick(H[i].before, KF_MOMENT_IMPACT);
        if (H[i].a != victor || H[i].v == victor) continue;
        if (imp + RP_EXCLUDE > hit || imp < t0 + RP_AFTER_GO + RP_LEAD_LEAST || imp + RP_TAIL_MAX >= t_end) continue;
        F[nf++] = H[i];
    }
    if (getenv("SM_MLG_REPLAY_DEBUG"))
        for (u32 i = 0; i < nh; i++)
            fprintf(stderr, "mlg: replay: hit P%d on P%d at %u, %.1f%%%s\n", H[i].a + 1, H[i].v + 1, (unsigned)kf_moment_tick(H[i].before, KF_MOMENT_IMPACT), (double)H[i].dmg, H[i].kill ? ", KO" : "");
    free(H);
    NsWindow w[NS_MAX_SCENES];
    const s32 nw = nf ? nightscene_choose(F, nf, t0 + RP_AFTER_GO, 0u, w) : 0;
    RpSec c[NS_MAX_SCENES];
    s32 nc = 0;
    for (s32 i = 0; i < nw; i++) {
        f32 dmg = 0.0F;
        s32 cnt = 0;
        for (u32 k = 0; k < nf; k++) {
            const u32 tk = kf_moment_tick(F[k].before, KF_MOMENT_IMPACT);
            if (tk + RP_CL_BEFORE < w[i].hit || tk > w[i].hit + RP_CL_AFTER) continue;
            dmg += F[k].dmg, cnt++;
        }
        RpSec *r = &c[nc++];
        memset(r, 0, sizeof *r);
        r->hit = w[i].hit, r->a = (s8)w[i].attacker, r->v = (s8)w[i].victim, r->dmg = dmg, r->nhits = (u8)(cnt > 255 ? 255 : cnt);
        r->kind = w[i].kill ? RP_KO : cnt >= 2 ? RP_COMBO : RP_HIT;
        r->rank = (w[i].kill ? 1000.0F : 0.0F) + dmg + 4.0F * (f32)(cnt > 0 ? cnt - 1 : 0);
    }
    free(F);
    // the best RP_MAX, apart
    RpSec pk[RP_MAX];
    s32 np = 0;
    bool taken[NS_MAX_SCENES] = { false };
    while (np < RP_MAX) {
        s32 b = -1;
        for (s32 i = 0; i < nc; i++) {
            bool near = taken[i];
            for (s32 q = 0; q < np && !near; q++) near = (c[i].hit > pk[q].hit ? c[i].hit - pk[q].hit : pk[q].hit - c[i].hit) < RP_APART;
            if (!near && (b < 0 || c[i].rank > c[b].rank)) b = i;
        }
        if (b < 0) break;
        taken[b] = true, pk[np++] = c[b];
    }
    // rising: the best last (a tie: the match's order)
    for (s32 x = 1; x < np; x++)
        for (s32 y = x; y > 0 && (pk[y].rank < pk[y - 1].rank || (pk[y].rank == pk[y - 1].rank && pk[y].hit < pk[y - 1].hit)); y--) {
            const RpSec t = pk[y];
            pk[y] = pk[y - 1], pk[y - 1] = t;
        }
    if (np) pk[np - 1].best = true;
    for (s32 j = 0; j < np; j++) {
        D.rp_sec[j] = pk[j];
        sec_times(np, j, &D.rp_sec[j]);
        static const char *const kKind[] = { "a KO", "a combo", "a hit", "the final blow" };
        SDL_Log("mlg: replay moment %d of %d: P%d on P%d at World tick %u (%s, %.0f%% over %d hit%s, rank %.0f)%s, song %.2f .. %.2f s, the hit at %.2f", (int)j + 1, (int)np,
                pk[j].a + 1, pk[j].v + 1, (unsigned)pk[j].hit, kKind[pk[j].kind], (double)pk[j].dmg, (int)pk[j].nhits, pk[j].nhits == 1 ? "" : "s", (double)pk[j].rank,
                pk[j].best ? ", the best: the quickscope" : "", (double)D.rp_sec[j].t_cut, (double)D.rp_sec[j].t_end, (double)D.rp_sec[j].t_hit);
    }
    return np;
}

// The plan, once a cinematic (from the first cut on: the final blow's tick is known and the log is whole to it).
static void replay_plan(const FSession *s)
{
    if (D.rp_match != s->st.match_count) {
        for (s32 j = 0; j < RP_MAX; j++) free(D.rp_sec[j].init);
        memset(D.rp_sec, 0, sizeof D.rp_sec);
        D.rp_planned = D.rp_ok = false, D.rp_n = 0, D.rp_on = -1, D.rp_match = s->st.match_count;
    }
    if (D.rp_planned || !cine_on(s) || cine_tick(s) < mlgcine_start(MLG_STILLS)) return;
    D.rp_planned = true, D.rp_n = 0, D.rp_on = -1;
    const bool log = nightrec_ready(s) && !getenv("SM_MLG_NOLOG");
    const u32 hit = rp_final_hit(s);
    if (!log || !hit) return;
    const World *w = &s->sim.world;
    const s32 ae = s->st.closeup_attacker;
    const s32 victor = ae >= 0 && ae < w->nentities && w->entities[ae].kind == SM_KIND_FIGHTER ? w->entities[ae].fighter.port : -1;
    // ($SM_MLG_REPLAY_FINAL=1: the final blow's replay as before, for comparison)
    D.rp_n = victor >= 0 && !getenv("SM_MLG_REPLAY_FINAL") ? moments_choose(s, hit, victor) : 0;
    if (D.rp_n == 0) {
        RpSec *r = &D.rp_sec[0];
        memset(r, 0, sizeof *r);
        r->kind = RP_FINAL, r->hit = hit, r->a = r->v = -1, r->tail = mlgcine_freeze_records(s->st.closeup_stop);
        sec_times(1, 0, r);
        D.rp_n = 1;
        SDL_Log("mlg: replay: no moment of the victor (P%d) before the final blow's last %u ticks: the final blow again", victor + 1, (unsigned)RP_EXCLUDE);
    }
}

// Section j's first World (once): the footage from lead_hi before the hit, stepped to the hit to read the attacker's move's age there (the lead: the kill
// move's start), and the section's start stepped on from the same place. A section a frame, in the shots before the replay (mlgdir_observe).
static void replay_build(const FSession *s, s32 j)
{
    RpSec *r = &D.rp_sec[j];
    if (r->built) return;
    r->built = true;
    if (!D.rp_cur) D.rp_cur = calloc(1, sizeof(Sim)), D.rp_old = calloc(1, sizeof(Sim));
    if (!D.rp_tmp) D.rp_tmp = calloc(1, sizeof(Sim));
    if (!r->init) r->init = calloc(1, sizeof(Sim));
    if (!D.rp_cur || !D.rp_old || !D.rp_tmp || !r->init) return;
    u32 hi = r->lead_hi;
    const u32 g0 = nightrec_t0() + RP_AFTER_GO;   // (not into the countdown: its sign is drawn from the World)
    if (r->hit < g0 + hi) hi = r->hit > g0 + RP_LEAD_LEAST ? r->hit - g0 : RP_LEAD_LEAST;
    if (r->hit < nightrec_t0() + hi) hi = r->hit > nightrec_t0() ? r->hit - nightrec_t0() : 0u;
    if (hi < 4u || !nightrec_sim_at(D.rp_tmp, r->hit - hi)) return;
    *r->init = *D.rp_tmp;
    for (u32 k = 0; k < hi; k++)
        if (!nightrec_step(D.rp_tmp)) return;
    const World *w = &D.rp_tmp->world;
    const Entity *ea = NULL;
    if (r->kind == RP_FINAL) ea = s->st.closeup_attacker >= 0 && s->st.closeup_attacker < w->nentities ? &w->entities[s->st.closeup_attacker] : NULL;
    else ea = player_active_c(w, r->a);
    u32 lead = r->lead_lo;
    if (ea && ea->kind == SM_KIND_FIGHTER) {
        const u32 age = ea->sm.frame + RP_LEAD_PAD;
        lead = age < r->lead_lo ? r->lead_lo : age > r->lead_hi ? r->lead_hi : age;
    }
    if (lead > hi) lead = hi;
    for (u32 k = lead; k < hi; k++)
        if (!nightrec_step(r->init)) return;
    r->lead = lead, r->ok = true;
    if (getenv("SM_MLG_REPLAY_DEBUG"))
        fprintf(stderr, "mlg: replay section %d: hit %u lead %u tail %u (P%d, kind %d)\n", (int)j, (unsigned)r->hit, (unsigned)lead, (unsigned)r->tail, (int)r->a + 1, (int)r->kind);
}

// The section on show at song second T (D.rp_n > 0).
static s32 sec_at(f32 T)
{
    s32 j = 0;
    while (j + 1 < D.rp_n && T >= D.rp_sec[j + 1].t_cut) j++;
    return j;
}
// The cut and hit (song seconds) of the section at T, and it (NULL: none planned: the final blow's times).
static const RpSec *rp_times(f32 T, f32 *tc, f32 *th)
{
    const RpSec *r = D.rp_planned && D.rp_n > 0 ? &D.rp_sec[sec_at(T)] : NULL;
    *tc = r ? r->t_cut : song_of(mlgcine_start(MLG_REPLAY)), *th = r ? r->t_hit : MLG_REPLAY_HIT;
    return r;
}

// The footage's place (World ticks since the section's first, fractional) at song second T: the lead eased into slow motion to land on the hit (1.6 times
// the mean speed at the cut, 0.4 times it at the hit); then a moment's tail speeding up again (0.4 to 1.6), the final blow's stop creeping on to the pause.
static f32 replay_pos(const RpSec *r, f32 T)
{
    const f32 L = (f32)r->lead, F = (f32)r->tail;
    if (T <= r->t_cut) return 0.0F;
    if (T < r->t_hit) {
        const f32 u = (T - r->t_cut) / (r->t_hit - r->t_cut);
        return L * u * (1.6F - 0.6F * u);
    }
    const f32 v = clamp01((T - r->t_hit) / (r->t_end - r->t_hit));
    return L + F * (r->kind == RP_FINAL ? v : v * (0.4F + 0.6F * v));
}

// Step the replay's worlds to the frame's place (the section's first World again on a cut or a seek back).
static void replay_observe(const FSession *s, f32 alpha)
{
    replay_plan(s);
    D.rp_ok = false, D.rp_a = D.rp_v = -1;
    if (!D.rp_n) return;
    const MlgCine m = mlgcine_at(cine_tick(s), alpha);
    const s32 j = sec_at(m.song);
    const RpSec *r = &D.rp_sec[j];
    replay_build(s, j);   // (built in the shots before; a seek straight into the replay builds it here)
    if (!r->ok) return;
    const f32 x = replay_pos(r, m.song);
    u32 target = (u32)x + 1u;
    if (target > r->lead + r->tail) target = r->lead + r->tail;
    D.rp_alpha = clamp01(x - (f32)(target - 1u));
    if (D.rp_on != j || D.rp_pos > target) *D.rp_cur = *r->init, *D.rp_old = *r->init, D.rp_pos = 0, D.rp_on = j;
    while (D.rp_pos < target) {
        *D.rp_old = *D.rp_cur;
        if (!nightrec_step(D.rp_cur)) break;
        D.rp_pos++;
    }
    if (D.rp_pos == 0) D.rp_alpha = 1.0F;
    D.rp_ok = true;
    const World *w = &D.rp_cur->world;
    if (r->kind == RP_FINAL) {
        D.rp_a = s->st.closeup_attacker, D.rp_v = s->st.closeup_victim;
    } else {
        const Entity *ea = player_active_c(w, r->a), *ev = player_active_c(w, r->v);
        D.rp_a = ea ? (s32)(ea - w->entities) : -1, D.rp_v = ev ? (s32)(ev - w->entities) : -1;
    }
}

// Before the replay: the plan and a section's first World a frame (from FALL on, so its first frame carries none).
static void replay_prepare(const FSession *s)
{
    const u32 c = cine_tick(s);
    if (c < mlgcine_start(MLG_FALL) || c >= mlgcine_start(MLG_REPLAY)) return;
    replay_plan(s);
    for (s32 j = 0; j < D.rp_n; j++)
        if (!D.rp_sec[j].built) return replay_build(s, j);
}

s32 mlgdir_replay_cues(const FSession *s, u32 *tick, bool *best, s32 cap)
{
    if (!cine_on(s)) return 0;
    replay_plan(s);
    s32 n = 0;
    for (s32 j = 0; j < D.rp_n && n < cap; j++) {
        if (D.rp_sec[j].kind == RP_FINAL) continue;
        tick[n] = (u32)((D.rp_sec[j].t_hit - MLG_SONG_AT) * 60.0F + 0.5F), best[n] = D.rp_sec[j].best, n++;
    }
    return n;
}

void mlgdir_observe(const FSession *s, const Sim *app_prev)
{
    if (s && s->st.closeup_kind == VTC_MLG && s->st.closeup) {   // (the victim seen while the cinematic runs: the KO's point after it)
        f32 kx, ky;
        (void)mlgdir_ko_point(s, &kx, &ky);
    }
    if (!cine_on(s)) {
        if (D.have_cur || D.mod) drop();
        return;
    }
    const World *w = match_world(s);
    if (!D.cur) D.cur = calloc(1, sizeof(Sim)), D.old = calloc(1, sizeof(Sim));
    if (!D.cur || !D.old) return;
    replay_prepare(s);
    if (rw_hold(s)) return observe_rewind(s);
    if (D.have_cur && D.match == s->st.match_count && w->tick == D.cur_tick) return;
    if (D.have_cur && D.match == s->st.match_count && w->tick == D.cur_tick + 1u) {   // a step: the world before it
        *D.old = *D.cur, D.have_old = true;
    } else if (app_prev && app_prev->assets == s->sim.assets && app_prev->world.tick + 1u == w->tick) {   // the first frame seen (or a seek): the app's copy from before the step
        *D.old = *app_prev, D.have_old = true;
    } else {
        *D.old = s->sim, D.have_old = true;
    }
    *D.cur = s->sim;
    D.cur_tick = w->tick, D.match = s->st.match_count, D.have_cur = true;
}

// Which tick the freeze's pose gap runs from and to at close-up tick c: the last step at or before it (0 the hit's own) and the next, or the
// cut when none is left. The drawn pose is between the world before the step and the world of it, so it reaches the latest record at the cut.
static f32 freeze_alpha(u32 c, f32 a, u32 stop)
{
    const u32 cut = mlgcine_start(MLG_STILLS);
    if (c >= cut) return 1.0F;
    u32 s0 = 0, s1 = cut;
    for (u32 k = c; k >= 1; k--)
        if (mlgcine_steps(k, stop)) { s0 = k; break; }
    for (u32 k = c + 1; k < cut; k++)
        if (mlgcine_steps(k, stop)) { s1 = k; break; }
    return clamp01(((f32)c + a - (f32)s0) / (f32)(s1 - s0));
}

// How far the freeze's camera move has gone (1 at the cut; RETURN creeps on).
static f32 move_at(const MlgCine *m)
{
    if (m->shot == MLG_FREEZE) {
        const f32 q = clamp01(m->sec / CAM_IN_S);
        return 1.0F - (1.0F - q) * (1.0F - q);
    }
    return 1.0F + CAM_CREEP * (m->shot == MLG_RETURN ? m->sec : 0.0F);
}

static f32 grade_at(const MlgCine *m, f32 *flash)
{
    *flash = 0.0F;
    if (m->shot == MLG_FREEZE) return smooth(m->sec / FREEZE_GRADE_S);
    if (m->shot == MLG_RESUME) {
        const f32 t = m->sec * 60.0F / RESUME_GRADE_TICKS;
        *flash = RESUME_FLASH * (1.0F - clamp01(t));
        return 1.0F - smooth(t);
    }
    return 1.0F;
}

bool mlgdir_frame(const FSession *s, f32 alpha, MlgFrame *f)
{
    memset(f, 0, sizeof *f);
    if (!cine_on(s)) return false;
    const u32 c = cine_tick(s);
    f->c = c;
    f->cine = mlgcine_at(c, alpha);
    const MlgShot sh = f->cine.shot;
    f->route = sh == MLG_FREEZE || sh == MLG_REPLAY || sh == MLG_RETURN || sh == MLG_RESUME ? MLGR_LIVE : MLGR_OWN;
    if (sh == MLG_REPLAY) {   // the replay's worlds (mlgdir_rewind_world puts its World in the session's place), in colour, hot, flashing on the beats
        replay_observe(s, alpha);
        f->prev = D.rp_ok ? &D.rp_old->world : NULL, f->alpha = D.rp_ok ? D.rp_alpha : 1.0F;
        const f32 bt = (f->cine.song - mlgcine_beat(MLG_NBEATS)) / MLG_BEAT_PERIOD, ph = bt - floorf(bt);
        f32 tc, th;
        (void)rp_times(f->cine.song, &tc, &th);   // (each moment's cut and hit)
        const f32 cut = 1.0F - clamp01((f->cine.song - tc) / 0.12F), hit = f->cine.song >= th ? expf(-(f->cine.song - th) * 7.0F) : 0.0F;
        const f32 fl = fmaxf(0.55F * cut, fmaxf(0.10F * expf(-ph * 9.0F), 0.6F * hit));
        f->grade = (PostGrade){ true, 1.45F, 1.18F, { 1.0F, 1.0F, 1.0F }, fl, 0.0F, 0.0F, NULL, NULL };
        return true;
    }
    if (f->route == MLGR_LIVE) {
        if (sh == MLG_RESUME && !rw_hold(s)) f->prev = NULL, f->alpha = alpha;
        else if (sh == MLG_RESUME) f->prev = fresh(s) ? old_world() : NULL, f->alpha = fresh(s) ? alpha : 1.0F;
        else if (fresh(s)) f->prev = pic_old(s), f->alpha = freeze_alpha(c, alpha, rw_ko(s) ? MLG_KO_SLOW : s->st.closeup_stop);
        else f->prev = NULL, f->alpha = 1.0F;
        f32 flash;
        const f32 e = grade_at(&f->cine, &flash);
        f->grade = (PostGrade){ true, 1.0F + (GRADE_SAT - 1.0F) * e, 1.0F + (GRADE_CONTRAST - 1.0F) * e,
                                { 1.0F + (GRADE_TINT_R - 1.0F) * e, 1.0F + (GRADE_TINT_G - 1.0F) * e, 1.0F + (GRADE_TINT_B - 1.0F) * e }, flash, 0.0F, e,
                                D.rim_ok ? (void *)mesh_target_native(D.fpos) : NULL, D.rim_ok ? (void *)mesh_target_native(D.spos) : NULL };
    }
    return true;
}

u32 mlgdir_fx_shift(const FSession *s)
{
    static u32 shift, match;
    if (!s || s->st.phase != SESSION_MATCH) return 0;
    if (match != s->st.match_count) match = s->st.match_count, shift = 0;
    if (cine_on(s)) {
        const u32 c = cine_tick(s), r = mlgcine_start(MLG_RESUME);
        if (rw_of(s)) {   // (the sim holds through the whole close-up: the effects' clock stands at the KO until the hold ends)
            const u32 hold = s->st.closeup_rw;
            shift = c < hold ? c : hold;
        } else shift = c < r ? c : r;
    }
    return shift;
}

// The theme background's clock (seconds): the picture's own time slows to a twentieth over the first 0.3 s of the cinematic and stays there to the
// resume (its pictures and swirl all but stop with the sim), and runs on from where it was after it (no jump). A pure function of the tick (a seek
// lands anywhere); after the cinematic it holds the last shift of the match.
f64 mlgdir_bg_time(const FSession *s, f32 alpha)
{
    static f64 shift, match;
    if (!s) return 0.0;
    if (match != (f64)s->st.match_count) match = (f64)s->st.match_count, shift = 0.0;
    if (s->st.phase == SESSION_MATCH && cine_on(s)) {
        const f64 r = (f64)mlgcine_start(MLG_RESUME), ramp = 18.0, cut = (f64)mlgcine_start(MLG_STILLS), ret = (f64)mlgcine_start(MLG_RETURN);
        f64 c = (f64)(cine_tick(s)) + (f64)alpha;
        if (c > r) c = r;
        // the background's own cinematic tick: FREEZE's, then held at the cut (STILLS to RETURN draw their own pictures), then creeping on through RETURN
        const f64 ce = c < cut ? c : c < ret ? cut : cut + (c - ret);
        const f64 u = ce < ramp ? ce / ramp : 1.0;
        const f64 rep = (f64)mlgcine_start(MLG_REPLAY), rp = c < rep ? 0.0 : c < ret ? c - rep : ret - rep;   // (the replay's ticks: at full speed)
        const f64 slowed = c - ce + 0.95 * (ramp * (u * u * u - 0.5 * u * u * u * u) + (ce > ramp ? ce - ramp : 0.0)) - rp;   // (the ticks the background did not run)
        shift = slowed;
    }
    return ((f64)s->st.tick + (f64)alpha - shift) / 60.0;
}

// The KO'"'"'s point in the game'"'"'s units: where the loser'"'"'s body is (it stays in the World to the decision), else where it was last seen in the cinematic.
bool mlgdir_ko_point(const FSession *s, f32 *x, f32 *y)
{
    static f32 kx, ky;
    static u32 km;
    static bool ko_ok;
    if (!s) return false;
    if (km != s->st.match_count) km = s->st.match_count, ko_ok = false;
    const World *w = match_world(s);
    const s32 v = s->st.closeup_victim;
    if (v >= 0 && (u32)v < w->nentities && w->entities[v].kind == SM_KIND_FIGHTER) {
        kx = w->entities[v].posture.pos.x, ky = w->entities[v].posture.pos.y, ko_ok = true;
    }
    if (!ko_ok) return false;
    *x = kx, *y = ky;
    return true;
}

bool mlgdir_hides_hud(const FSession *s) { return cine_on(s) && (rw_of(s) ? s->st.closeup <= s->st.closeup_rw : s->st.closeup < mlgcine_start(MLG_RESUME) + 1u); }
// (a rewind: the KO's effects belong to the freeze's KO pictures; from the first cut the pictures are of the copy from the hit)
bool mlgdir_hides_fx(const FSession *s) { return (rw_hold(s) && cine_tick(s) >= mlgcine_start(MLG_STILLS)) || (cine_on(s) && replay_on(s, cine_tick(s))); }
const World *mlgdir_rewind_world(const FSession *s)
{
    if (cine_on(s) && replay_on(s, cine_tick(s))) return D.rp_ok && D.rp_cur && D.rp_match == s->st.match_count ? &D.rp_cur->world : NULL;
    if (!rw_hold(s) || !fresh(s)) return NULL;
    if (rw_ko(s)) return &D.ko->world;
    return D.rw_stage > 0 ? &D.cur->world : NULL;
}

// ---- the camera ----
static Vec3 sub3(Vec3 a, Vec3 b) { return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 add3(Vec3 a, Vec3 b) { return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 mul3(Vec3 a, f32 k) { return (Vec3){ a.x * k, a.y * k, a.z * k }; }
static Vec3 lerp3(Vec3 a, Vec3 b, f32 t) { return add3(a, mul3(sub3(b, a), t)); }

// The freeze's pose of the camera at move m (0: the match camera): about the focus, turned right by yaw m, raised by pitch m, closer.
static CameraPersp posed(const CameraPersp *b, Vec3 focus, f32 m, f32 want_dist, f32 qd)
{
    const f32 d2r = 0.01745329252F;
    const Vec3 v = sub3(b->eye, focus);
    const f32 yaw = CAM_YAW_DEG * d2r * m, pit = CAM_PITCH_DEG * d2r * m;
    Vec3 r = { v.x * cosf(yaw) + v.z * sinf(yaw), v.y, -v.x * sinf(yaw) + v.z * cosf(yaw) };
    const f32 hz = sqrtf(r.x * r.x + r.z * r.z), dy = r.y;   // raise: the eye's elevation grows by pit
    const f32 el = atan2f(dy, hz) + pit, len = sqrtf(hz * hz + dy * dy), sc = hz > 1e-6F ? 1.0F / hz : 0.0F;
    r = (Vec3){ r.x * sc * len * cosf(el), len * sinf(el), r.z * sc * len * cosf(el) };
    // closer: to the distance at which the fighters fill about half the frame (want_dist, in the base's units), by the eased fraction qd of the way; the creep
    // after the cut (m > 1) goes on closer by a few per cent a second
    const f32 d0 = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    const f32 kt = want_dist > 0.0F && d0 > 1e-6F ? clamp01(want_dist / d0) : 1.0F - CAM_DOLLY;
    const f32 k = (1.0F + (kt - 1.0F) * (qd < 1.0F ? qd : 1.0F)) * (m > 1.0F ? 1.0F - 0.2F * (m - 1.0F) : 1.0F);
    CameraPersp o = *b;
    o.eye = add3(focus, mul3(r, k));
    o.at = lerp3(b->at, focus, qd < 1.0F ? qd : 1.0F);
    return o;
}

static bool focus_of(const FSession *s, Vec3 *focus, f32 *size, f32 *span)
{
    if (!fresh(s)) return false;
    Vec3 cv, ca;
    f32 hv, ha;
    const bool rp = cine_on(s) && replay_on(s, cine_tick(s)) && D.rp_ok;
    const World *w = rp ? &D.rp_cur->world : pic_world(s);   // (the replay frames its own footage: the moment's two)
    const s32 vi = rp ? D.rp_v : s->st.closeup_victim, ai = rp ? D.rp_a : s->st.closeup_attacker;
    if (!rp && rw_ko(s) && gameend_body_box(w, ai, 1.0F, &ca, &ha)) {   // (a rewind's freeze: the victim is at the blast line; the victor alone)
        *focus = ca, *size = ha, *span = ha * 0.5F;
        return true;
    }
    if (!gameend_body_box(w, vi, 1.0F, &cv, &hv) && !gameend_body_box(w, ai, 1.0F, &cv, &hv)) return false;
    if (!gameend_body_box(w, ai, 1.0F, &ca, &ha)) ca = cv, ha = hv;
    *focus = lerp3(cv, ca, 0.3F);
    *size = (hv > ha ? hv : ha) + fabsf(cv.y - ca.y);
    *span = fabsf(cv.x - ca.x) + (hv > ha ? hv : ha) * 0.5F;
    return true;
}

// The push-in's fraction at a shot's tick: continuous over FREEZE's 4.5 s (a gentle ease at both ends), whole after it.
static f32 push_at(const MlgCine *m)
{
    if (m->shot != MLG_FREEZE) return 1.0F;
    const f32 q = clamp01(m->sec / CAM_IN_S);
    return 0.5F * (q + smooth(q));
}

bool mlgdir_camera(const MlgFrame *f, const FSession *s, const CameraPersp *base, f32 aspect, CameraPersp *out)
{
    Vec3 focus;
    f32 size, span;
    if (f->route != MLGR_LIVE || !base || !focus_of(s, &focus, &size, &span)) return false;
    // the distance at which the two fighters fill about half the frame's height (and no more than ~70% of its width)
    const f32 t = tanf(base->fovy_deg * 0.5F * 0.01745329252F);
    f32 want = size / t;
    const f32 wide = span / (1.4F * (aspect > 0.1F ? aspect : 1.0F) * t);
    if (wide > want) want = wide;
    MlgCine m = f->cine;
    if (m.shot == MLG_REPLAY) {   // the pause's framing (RETURN's first), pushed in a little more on each beat, under a heavy hand-held shake
        MlgCine e = m;
        e.shot = MLG_RETURN, e.sec = 0.0F;
        f32 tc, th;
        const RpSec *r = rp_times(m.song, &tc, &th);
        CameraPersp b = *base;
        if (r && r->kind != RP_FINAL) b.at = focus, b.eye = add3(focus, sub3(base->eye, base->at));   // (a moment elsewhere on the stage: the match camera's angle, on it)
        *out = posed(&b, focus, move_at(&e), want, 1.0F);
        const Vec3 v = sub3(out->eye, out->at);
        const f32 ts = m.sec, T = m.song, dist = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
        const f32 bt = (T - mlgcine_beat(MLG_NBEATS)) / MLG_BEAT_PERIOD, ph = bt - floorf(bt);
        const f32 hit = T >= th ? expf(-(T - th) * 4.0F) : 0.0F;
        const f32 amp = 0.034F + 0.05F * expf(-ph * 6.0F) + 0.07F * hit;   // (of the distance: always shaking, kicked on each beat and at the hit)
        const f32 ox = sinf(ts * 37.0F) * 0.6F + sinf(ts * 61.0F + 1.3F) * 0.4F, oy = sinf(ts * 43.0F + 0.7F) * 0.6F + sinf(ts * 71.0F + 2.1F) * 0.4F;
        const f32 push = 0.92F - 0.08F * expf(-ph * 7.0F) - 0.08F * smooth((T - tc) / (r && r->kind != RP_FINAL ? 1.4F : 4.0F));   // (closer than the pause, a punch on each beat, a slow push over the section)
        out->eye = add3(out->at, mul3(v, push));
        const Vec3 sh = { ox * amp * dist * 0.5F, oy * amp * dist * 0.5F, 0.0F };
        out->eye = add3(out->eye, sh), out->at = add3(out->at, mul3(sh, 0.6F));
        const f32 ang = (sinf(ts * 29.0F + 0.4F) * 3.0F + sinf(ts * 53.0F) * 1.5F) * (1.0F + 3.0F * hit) * 0.01745329252F;
        out->up = (Vec3){ -sinf(ang), cosf(ang), 0.0F };
        return true;
    }
    if (m.shot == MLG_RESUME) {
        MlgCine e = m;
        e.shot = MLG_RETURN, e.sec = (f32)(mlgcine_start(MLG_RESUME) - mlgcine_start(MLG_RETURN)) / 60.0F;   // the held pose at its end
        const CameraPersp held = posed(base, focus, move_at(&e), want, 1.0F);
        const f32 u = smooth(m.sec * 60.0F / RESUME_CAM_TICKS);
        out->eye = lerp3(held.eye, base->eye, u), out->at = lerp3(held.at, base->at, u), out->fovy_deg = base->fovy_deg;
        return true;
    }
    *out = posed(base, focus, move_at(&m), want, push_at(&m));
    return true;
}

bool mlgdir_shake(const FSession *s, f32 alpha, CameraPersp *cp)
{
    if (!s || !s->st.cine_end || s->st.phase != SESSION_MATCH || !s->st.timer) return false;
    const f32 t = ((f32)s->st.timer - 1.0F + alpha) / 60.0F / RUMBLE_S;
    if (t >= 1.0F) return false;
    const f32 amp = (1.0F - t) * (1.0F - t), ph = t * RUMBLE_S * 60.0F;
    const Vec3 v = sub3(cp->eye, cp->at);
    const f32 dist = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    const f32 ox = sinf(ph * 1.9F) * 0.8F + sinf(ph * 3.3F) * 0.5F, oy = sinf(ph * 2.3F + 1.0F) * 0.7F + sinf(ph * 4.1F) * 0.4F;
    const f32 rot = sinf(ph * 2.7F + 0.5F) * RUMBLE_ROT_DEG * 0.01745329252F * amp;   // (a turn of the view about the eye)
    const f32 sx = ox * RUMBLE_POS * dist * amp, sy = oy * RUMBLE_POS * dist * amp;
    // the view turns about the eye's own axis (a true roll: the up vector leans, the eye and interest shake by their offsets)
    cp->eye = (Vec3){ cp->eye.x + sx, cp->eye.y + sy, cp->eye.z };
    cp->at.x += sx, cp->at.y += sy;
    const f32 ang = rot * 2.0F;
    cp->up = (Vec3){ -sinf(ang), cosf(ang), 0.0F };
    return true;
}

// ---- the frame ----
// The rim lights' targets from the frame's camera `cam` (called inside the frame, before the scene's draw; the targets draw as any mid-frame target).
void mlgdir_rim_capture(Models *m, const FSession *s, MlgFrame *f)
{
    const CameraPersp *cam = D.cam_ok ? &D.cam : NULL;
    D.rim_ok = false;
    if (!m || !cam || !s || f->route != MLGR_LIVE || f->cine.shot == MLG_REPLAY || !fresh(s)) return;   // (the replay: no rims)
    if (f->grade.sat >= 0.999F && f->grade.flash <= 0.0F) return;   // (no rims once the colour is back)
    if (!D.fpos) D.fpos = mesh_target_create_float(RIM_W, RIM_H), D.spos = mesh_target_create_float(RIM_W, RIM_H);
    if (!D.fpos || !D.spos) return;
    const f32 ra = D.aspect > 0.1F ? D.aspect : (f32)RIM_W / (f32)RIM_H;
    mesh_target_begin(D.spos, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    models_draw_scene_world_sc(m, s, match_world(s), f->prev, f->alpha, cam, ra, RIM_W, RIM_H, 1, D.sc, D.cc, D.ch);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(D.spos);
    mesh_target_begin(D.fpos, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    models_draw_scene_world_sc(m, s, match_world(s), f->prev, f->alpha, cam, ra, RIM_W, RIM_H, 3, D.sc, D.cc, D.ch);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(D.fpos);
    if (D.fbw && D.fbh) mesh_viewport_reset(D.fbw, D.fbh);
    D.rim_ok = true;
    f->grade.fpos = (void *)mesh_target_native(D.fpos), f->grade.spos = (void *)mesh_target_native(D.spos);
}

void mlgdir_note_camera(const CameraPersp *cam, f32 unit_scale, Vec2 cam_center, Vec2 cam_half, u32 fb_w, u32 fb_h) { D.cc = cam_center, D.ch = cam_half; D.fbw = fb_w, D.fbh = fb_h; D.cam = *cam, D.sc = unit_scale, D.cam_ok = true; }

void mlgdir_pre_frame(Models *m, const FSession *s, f32 alpha, f32 aspect, const CameraPersp *base)
{
    MlgFrame f;
    (void)base;
    D.aspect = aspect;
    D.rim_ok = false;
    if (!mlgdir_frame(s, alpha, &f)) return D.cam_ok = false, (void)0;
    if (f.cine.shot < MLG_FALL && fresh(s)) mlg_trick_prewarm(&(MlgShotCtx){ m, s, f.cine, alpha, aspect, 0, 0, pic_world(s), pic_old(s) });   // (the trickshot's actors and backdrop, ready by its first frame)
    if (f.route == MLGR_LIVE && f.cine.shot == MLG_FREEZE && fresh(s)) {   // the stills' replays are built over the freeze, a little a frame
        const MlgShotModule *pm = mlgdir_modules(MLG_STILLS);
        if (pm && pm->prepare) pm->prepare(&(MlgShotCtx){ m, s, f.cine, alpha, aspect, 0, 0, cur_world(), old_world() }), D.prepared = pm;
    }
    if (f.route == MLGR_OWN) {
        const MlgShotModule *mod = mlgdir_modules(f.cine.shot);
        if (mod != D.mod) {
            if (D.mod && D.mod->release) D.mod->release();
            D.mod = mod, D.shot = f.cine.shot;
            if (D.prepared == mod) D.prepared = NULL;
        }
        if (mod && mod->pre_frame && fresh(s)) mod->pre_frame(&(MlgShotCtx){ m, s, f.cine, alpha, aspect, 0, 0, cur_world(), old_world() });
    } else if (D.mod) {
        if (D.mod->release) D.mod->release();
        D.mod = NULL;
    }
}

void mlgdir_warm(const MlgFrame *f)
{
    if (f && f->route == MLGR_LIVE && f->cine.shot == MLG_FREEZE) mlg_stills_warm();
}

bool mlgdir_draw_own(Models *m, const FSession *s, const MlgFrame *f, f32 alpha, u32 w, u32 h)
{
    if (!D.mod || !D.mod->draw || !fresh(s)) return false;
    return D.mod->draw(&(MlgShotCtx){ m, s, f->cine, alpha, h ? (f32)w / (f32)h : 1.0F, w, h, cur_world(), old_world() });
}

void mlgdir_placeholder(const MlgFrame *f, UiDrawList *dl, f32 x0, f32 y0, f32 x1, f32 y1)
{
    static const char *const kName[MLG_SHOTS] = { "", "FREEZE", "STILLS", "FALL", "RUN", "RUNUP", "SPIN", "POV", "NOSCOPE", "REPLAY", "RETURN", "RESUME" };
    char line[96];
    const f32 w = x1 - x0, h = y1 - y0;
    uidl_rect(dl, x0, y0, w, h, ui_rgba(18, 18, 30, 255));
    snprintf(line, sizeof line, "%s", kName[f->cine.shot]);
    uidl_text(dl, x0 + w * 0.08F, y0 + h * 0.36F, h * 0.12F, ui_rgba(255, 255, 255, 255), line);
    if (f->cine.shot == MLG_STILLS) snprintf(line, sizeof line, "still %d of %d   song %.2f s", (int)f->cine.still + 1, MLG_NSTILLS, (double)f->cine.song);
    else snprintf(line, sizeof line, "song %.2f s   shot %.2f s", (double)f->cine.song, (double)f->cine.sec);
    uidl_text(dl, x0 + w * 0.08F, y0 + h * 0.52F, h * 0.04F, ui_rgba(180, 200, 255, 255), line);
    uidl_rect(dl, x0 + w * 0.08F, y0 + h * 0.62F, w * 0.84F, h * 0.025F, ui_rgba(60, 60, 90, 255));
    uidl_rect(dl, x0 + w * 0.08F, y0 + h * 0.62F, w * 0.84F * clamp01(f->cine.u), h * 0.025F, ui_rgba(120, 255, 140, 255));
}

// The replay's overlays' clock (mlgdirector.h MlgHype).
bool mlgdir_hype(const FSession *s, f32 alpha, MlgHype *h)
{
    memset(h, 0, sizeof *h);
    if (!s || s->st.phase != SESSION_MATCH || !cine_on(s)) return false;
    const f32 rep = (f32)mlgcine_start(MLG_REPLAY), ret = (f32)mlgcine_start(MLG_RETURN);
    const f32 t0 = MLG_SONG_AT + rep / 60.0F;
    h->seed = s->st.match_count * 0x9E3779B1u ^ (u32)s->st.closeup_victim;
    const MlgCine m = mlgcine_at(cine_tick(s), alpha);
    if (m.shot != MLG_REPLAY && m.shot != MLG_RETURN) return false;   // (cleared by the pause: nothing of them after it)
    const f32 ct = (f32)cine_tick(s) + alpha;
    h->song = m.song, h->k = 1.0F, h->scale = 1.0F;
    // the section's hit (the pause: the last's), its kind and whether it is the quickscope's
    f32 tc, th;
    const RpSec *r = rp_times(m.shot == MLG_REPLAY ? m.song : song_of(mlgcine_start(MLG_RETURN)) - 0.001F, &tc, &th);
    h->hit_t = th - t0, h->cut_t = tc - t0;
    h->kind = r ? r->kind : MLG_HYPE_FINAL, h->nhits = r ? r->nhits : 1, h->scope = r && r->best && r->kind != RP_FINAL;
    if (m.shot == MLG_REPLAY) {
        h->t = (ct - rep) / 60.0F;
    } else {   // the pause: held where the replay left them, and cleared in HYPE_EXIT_S: a last swell, then shrinking to nothing as they fade
        const f32 u = (ct - ret) / 60.0F / HYPE_EXIT_S;
        if (u >= 1.0F) return false;
        h->t = (ret - rep) / 60.0F, h->frozen = true;
        h->k = 1.0F - smooth(u), h->scale = (1.0F - u * u) * (1.0F + 0.6F * u);
    }
    // the victim's place in the World drawn (the replay's, else the match's)
    const bool rp = !h->frozen && D.rp_ok && D.rp_match == s->st.match_count;
    const World *w = rp ? &D.rp_cur->world : &s->sim.world;
    const s32 vi = rp ? D.rp_v : s->st.closeup_victim;
    Vec3 c;
    f32 hh;
    if (vi >= 0 && gameend_body_box(w, vi, 1.0F, &c, &hh)) h->focus_ok = true, h->fx = c.x, h->fy = c.y;
    return true;
}

