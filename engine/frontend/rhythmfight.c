// rhythmfight.c — see rhythmfight.h. The conductor is generic; what it needs to know about a game is that game's table (rhythmfight_game.h,
// rf_<game>.c). Its scripts press the canonical (GameCube-shaped) pad; its distances are Melee units on Final Destination (a game's positions
// read through RfGameOps.unit, the stage-relative limits through the stage factor: RF_SK).
//
// The plan is a chain of exchanges. Exchange k's script covers both pads from its first tick t0 to its contact tick (the last tick of the
// script); exchange k+1 starts on the tick after that contact, from the state the lookahead predicted for it (the fighters still in hitlag,
// hitstun, shield stun, a dodge or the move's end lag: the mode's act-out rules let them leave those on a new input). So the next exchange is
// planned while the current one plays, and contacts can land on consecutive beats.
#include "rhythmfight.h"

#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "rhythmfight_game.h"
#include "sm_assets.h"
#include "sm_param.h"
#include "sm_player.h"

#define RF_SCRIPT_MAX 420
#define RF_MAX_CANDS 200
#define RF_MAX_FITS 16
#define RF_FITS_WANT 6       // attacks fitted to the target before the responses are tried
#define RF_TRY_FITS 6        // fitted attacks a defender's response is tried against
#define RF_PICK 5            // plans that hold compared by their aftermath before one is taken
#define RF_LOG_MAX 4096
#define RF_QUEUE 6           // plans made ahead of the live tick
#define RF_BUDGET_IDLE_MS 2.0   // the frame's own planning time while the display gives idle turns (budget_max_ms still when a plan is due soon)
#define RF_IDLE_MAX_MS 33.0  // an idle turn (rhythmfight_idle_begin) gives the turn back after this long even when not asked to
#define RF_READY_MAX 60      // ticks the readiness probe looks ahead
#define RF_TRAJ (RF_READY_MAX + 30)   // ticks of the fighters' predicted paths (left alone, with their wavelands)
#define RF_DASH_MAX 48       // ticks of the measured dash-and-run distance table
#define RF_HOP_MAX 64        // ticks of the measured jump tables (a full hop drifting forward; the same with a double jump)
#define RF_DJ_AT 8           // (the table's double jump: this many ticks after leaving the ground)
#define RF_TAIL 24           // neutral ticks after a contact that must keep both on the stage
#define RF_EDGE_TAIL 70.0F   // a plan whose tail leaves a fighter beyond this is refused (FD's ledges are at +-85.6)
#define RF_LOST_X 76.0F      // a fighter beyond this (or below the stage) at an exchange's start: the last-resort reset (a teleport, logged)
#define RF_START_X 16.0F     // where that reset puts them: +-this, facing each other
#define RF_MAX_IDLE 4        // idle beats in a row before the last-resort reset
// the air params' defaults (RfConfig.air; research/ui/rhythm_fight.md §9)
#define RF_AIR_JUMPS 1       // mid-air jumps added
#define RF_AIR_SPEED 1.4F    // air speed and drift acceleration x
#define RF_AIR_FRICTION 0.5F // air friction x
#define RF_KB 0.7F           // knockback x (rule.kb.mul)
#define RF_AERIAL_BIAS 1.0F  // the planner's preference for aerials
// chart targets (RfConfig.list; research/ui/rhythm_fight.md §10)
#define RF_REST_GAP 150      // a target farther than this from an exchange's start: a REST first (both stand) ...
#define RF_REST_LEAD 90      // ... up to this many ticks before it, then the exchange is planned as usual
#define RF_SPAN_DEFAULT 40.0 // the aftermath's "next beat" after the last target (ticks)
// filler (RfConfig.filler; research/ui/rhythm_fight.md §14): neutral play where the fighters used to stand
#define RF_FILL_SEG_MIN 20   // a filler segment's length (a rest, the time after the last target): this many ticks...
#define RF_FILL_SEG_MAX 40   // ...to this many, each one checked in the lookahead (no contact, both back on the ground able to act)
#define RF_FILL_TRIES 6      // variants tried for a segment before it falls back to both standing
#define RF_DECO_MIN 10       // an exchange's wait this long (a fighter free, no input) gets filler
#define RF_DECO_TAIL 6       // ...ending this many ticks before the fighter's next planned input
#define RF_DECO_QUIET (RF_BLOB_FAR + 2)   // ...the ones that make a sound this many before the contact (none where its blob is picked)
#define RF_DECO_TRIES 3      // variants tried per fighter before the plan keeps its plain wait
#define RF_BLOW_EDGE 74.0F   // a critical blow's loser may fly this far out in the tail (short of RF_LOST_X: no reset after it)
#define RF_FAR ((s64)1 << 40)   // a target index past the list's ends

enum { M_JAB, M_FTILT, M_UTILT, M_DTILT, M_FSMASH, M_USMASH, M_DSMASH, M_DASHATK, M_NAIR, M_FAIR, M_BAIR, M_DAIR, M_UAIR, M_COUNT };
#define M_NONE 0xFF
static const char *const kMoveName[M_COUNT] = { "jab", "ftilt", "utilt", "dtilt", "fsmash", "usmash", "dsmash", "dash attack", "nair", "fair", "bair", "dair", "uair" };
static const char *const kKindName[RFK_COUNT + 2] = { "hit", "trade", "clank", "shield", "spot dodge", "roll", "none", "idle" };
// movements: a fighter's way across the stage before its move (or instead of one)
// (MV_AIR: in the air, from a hop or from where it already is: a drift, a double jump, a fast fall, the aerial at the end)
enum { MV_NONE, MV_WALK, MV_DASH, MV_WAVEDASH, MV_JUMP, MV_AIR, MV_COUNT };
static const char *const kMovName[MV_COUNT] = { "stand", "walk", "dash", "wavedash", "jump", "air" };
_Static_assert(MV_COUNT == RF_MOVEMENTS, "RfStats.by_mov");
static bool aerial_move(s32 m) { return m >= M_NAIR && m < M_COUNT; }
static bool grounded_move(s32 m) { return m <= M_DASHATK; }

// a rollout's contacts, as the hit log shows them (the first tick of each)
enum { EV_HIT_AD = 1, EV_HIT_DA = 2, EV_SHIELD_AD = 4, EV_CLANK = 8, EV_SHIELD_DA = 16 };
#define EV_ANY (EV_HIT_AD | EV_HIT_DA | EV_SHIELD_AD | EV_CLANK | EV_SHIELD_DA)

typedef struct RfScript {
    PadFrame p[2][RF_SCRIPT_MAX];
    s32 n;
} RfScript;

typedef struct RfAct {   // one fighter's part of an exchange: a movement, then a normal (M_NONE: the movement only)
    u8 mov, mlen;        // MV_*, its ticks (a walk's or dash's length)
    s8 mdir;             // +1 toward the other fighter, -1 away
    u8 move, mvar;       // the normal; mvar: a dash attack's dash length / an aerial's press after the hop (3: no hop, already airborne)
    u8 gap;              // idle ticks between the movement and the move
    u8 turn;             // a standing turn first (the other fighter is behind)
    u8 hop;              // MV_AIR: 0 already airborne, 1 a short hop, 2 a full hop first
    u8 dj, ff;           // MV_AIR: the double jump's tick, the fast fall's (from the act's start; 0: none); the aerial is pressed at mlen
} RfAct;

typedef struct RfFit {   // an attack fitted so its contact with the defender (moving by `dm`) lands on `target`
    RfAct a, dm;
    s32 j;               // the attacker's first input, ticks after t0
    s64 target;
    f32 score;
} RfFit;

// The conductor's own state that each plan's job moves on (its random numbers, the kinds' bag, who attacks next, the last target taken, ...),
// as it was when a job started: a rebase (a checksum miss, new targets) drops the plans not started yet, and this goes back to the first of
// them, so what follows doesn't depend on how far ahead of the match the planner had got (chain_save / chain_load).
typedef struct RfChain {
    u32 rng, frng;
    s32 kind_bag[RFK_COUNT], nbag, bag_i;
    u8 next_attacker, recent[3];
    s64 last_beat_idx, rest_beat;
    s32 idle_beats;
} RfChain;

typedef struct RfPlan {
    RfScript sc;           // both pads from t0 to the contact (sc.n = contact - t0 + 1)
    s64 t0, beat;
    s64 contact;           // the planned contact tick: the beat, or `lead` ticks before it (the hit sound's peak on the beat)
    s32 lead;
    u32 snap_sfx;          // cfg.snap_peaks: the hit sound the app delays, and by how much (ms)
    f32 snap_ms;
    u64 sum;               // the World's checksum expected at t0 (after its patches)
    bool patch_pct, patch_pos;   // at t0: both percents reset / the last-resort repositioning (a teleport)
    u32 sfx[8];            // the game's sounds started at the contact (the lookahead's events), up to 8: the hit sounds (not voices or steps)
    s32 nsfx;
    u32 wsfx[32];          // ...and those started around it (from RF_BLOB_FAR ticks before, not before t0, to RF_BLOB_POST after), with their ticks
    s8 wdt[32];            // from the contact: the BLOB's pick when the contact has no hit sound (a dodge's swing; rf_blob_sound)
    s32 nw;
    u8 kind, attacker, move_a, move_d, mov_a, mov_d;
    bool missed, fallback, align_failed, idle;
    bool rest;             // (list mode) a rest before a far target: both stand (or filler); not an exchange, not logged
    bool fill;             // a rest (or idle plan) given filler inputs (research/ui/rhythm_fight.md §14)
    u8 blow;               // a critical blow (its index + 1): at t0 the loser's percent is set to blow_pct (after the other patches)
    bool blow_ko;          // ...a KO blow: the loser may leave the stage (and die) in the tail
    bool bad_contact;      // (finish: the contact itself wasn't the kind's on its tick; the tail never ran)
    u8 blow_loser;
    f32 blow_pct;
    f32 gap0, travel_a, travel_d;   // the fighters' distance at t0; how far each moved by the contact
    bool launch, air, aerial;   // the contact launched a fighter; a fighter was airborne at it; an aerial was in it
    RfChain ch0;           // the conductor's state when this plan's job started (chain_load on a rebase)
    bool good;             // the aftermath leaves both able to act on the ground in time for the next beat, away from the ledges
    f32 after;             // the aftermath's score (higher is better): both near the centre, near each other and on the ground at the tail's end
} RfPlan;

typedef struct RfCkCache RfCkCache;

typedef struct RfRoll {
    s64 first[5];          // the first tick of each EV_* bit's contact (-1: none)
    s64 any;               // the first tick of any contact
    bool d_intangible, a_active;   // at the target tick
    bool ok;               // nobody off the stage
    f32 near;              // (debugging) the fighters' closest approach, and its tick
    s64 near_t;
} RfRoll;

typedef struct RfJob {
    RfChain ch0;           // the conductor's state when the job started
    u64 work0;             // rollout ticks (stepped or from checkpoints) when it started
    bool active;
    s32 phase;             // 0 fit attacks, 1 the defender's response, 2 done
    u8 kind, attacker, pref_attacker;
    bool swapped, fb_mode, missed;
    bool rest;             // (list mode) the next target is far: this job is a rest up to shortly before it
    bool tail;             // (list mode, filler on) past the last target (or none yet): a filler segment
    bool hold;             // a segment of neutral play up to hold_end (a blow's winner not known yet; a fighter KO'd)
    s64 hold_end;
    bool wait;             // the next target is a blow whose winner isn't known and there's no room for a hold: nothing until it is
    s32 blow;              // the target is critical blow `blow` (-1: an ordinary one)
    s32 target_try;        // 0: the wanted beat, 1..: later beats
    s64 target, beat;      // the contact tick wanted, its beat
    s32 ready[2];          // the first tick (after t0) each fighter can act on a new input
    s32 pre[2];            // its waveland's tick when it's airborne then (-1: none)
    s32 gready[2];         // the first tick it can act on the ground (after that waveland)
    f32 rx[2];             // their x there
    f32 tx[2][RF_TRAJ], ty[2][RF_TRAJ];   // each fighter's predicted path from t0 (left alone, with its waveland)
    f32 fx[2][RF_TRAJ], fy[2][RF_TRAJ];   // ... with no input at all (a launched fighter's flight, no waveland)
    s8 rface[2];
    bool rair[2];
    RfAct c[RF_MAX_CANDS];
    s32 nc, ci;
    RfAct dms[6];
    s32 ndm, di;
    RfFit fit[RF_MAX_FITS];
    s32 nfit, oi, ri;
    RfPlan out, best;      // the plan being tried; the best one so far (by its aftermath)
    bool have_out, have_best;
    s32 nacc, best_fi, best_ri;
    s32 fits_want, try_fits;   // how many attacks to fit, and to try responses against, before settling (more when nothing good is found)
    u32 why[5];            // (debugging) fits refused: off the stage, lost when moved, too late from the ready tick, another contact first, didn't converge
} RfJob;

// The checkpoint cache. Most rollouts of a plan share a long first part with an earlier one: the start delays of one approach, the
// defender's responses against one fitted attack (the same script up to a few ticks before the contact). The sim is a function of its
// state and the pads, so a rollout whose pads equal an earlier rollout's for its first c ticks may start from that rollout's state after c
// ticks, and its per-tick observations for those ticks (roll's contacts, intangibility, active hitboxes, a fighter off the stage) are the
// earlier rollout's. A rollout so started ends in the same state, with the same result, as one stepped from the base. Only roll() uses it;
// every entry is dropped when the base changes (base_gen).
#define RF_CK_RECS 24        // rollouts remembered (their pads and observations)
#define RF_CK_STATES 24      // states kept (about 1 MB each), shared by the remembered rollouts
#define RF_CK_STRIDE 8       // a rollout saves its state every this many ticks...
#define RF_CK_MIN 4          // ...and where it parted from the rollout it started from; a checkpoint is used when it skips at least this many
// a tick's observations (ck_obs): bits 0-4 scan(w, 0, 1); then each port's intangibility, each port's active hitbox, either one off the stage
// (roll's edge), each one alive, each one down (missing, dead or below the stage: ft_off whatever the edge); and both fighters' x
enum { CKO_SCAN = 31, CKO_INT0 = 1 << 5, CKO_INT1 = 1 << 6, CKO_ACT0 = 1 << 7, CKO_ACT1 = 1 << 8, CKO_OFF = 1 << 9, CKO_LIVE0 = 1 << 10, CKO_LIVE1 = 1 << 11,
       CKO_LOW0 = 1 << 12, CKO_LOW1 = 1 << 13 };
typedef struct RfCkRec {
    u64 gen;               // the base it ran from (0: free)
    s32 n;                 // ticks it stepped (observed)
    u64 pad[RF_SCRIPT_MAX];   // both pads of each tick (port 0 low, port 1 high: two 8-byte frames hashed into one word, compared exactly below)
    PadFrame p[2][RF_SCRIPT_MAX];
    u16 obs[RF_SCRIPT_MAX];
    f32 x[2][RF_SCRIPT_MAX];
    u32 used;
} RfCkRec;
typedef struct RfCkState {
    s32 rec, tick;         // the rollout it belongs to (-1: free) and the ticks stepped from the base
    u32 used;
    u8 *buf;
} RfCkState;
struct RfCkCache {
    RfCkRec rec[RF_CK_RECS];
    RfCkState st[RF_CK_STATES];
    u32 clock;
    bool off;              // (no memory: every rollout from the base)
    u64 bgen;              // the base the fighters' x at the base (bx) are of
    f32 bx[2];
};

// The planner's stack. The plan is a long search (Ultimate's: up to a second of rollouts), and its work has to be spread over the match's
// ticks to the tick (a single rollout can be several ms). So the job runs on a thread of its own as a coroutine: rhythmfight_step hands it
// the turn and waits; it plans until its time is spent (checked before each rollout tick) and hands the turn back. Only one of the two runs at
// a time, so the sim's code (whose games keep tick-scoped statics) never runs on both at once, and nothing here needs a lock. The plans
// don't depend on when the planner runs (a plan is a function of its base and the inputs it's given: blow_known), so they are the same
// however much time it gets; only the stalls (a plan finished at once when one is due) depend on it.
typedef struct RfCo {
    pthread_t th;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    s32 turn;              // 0: the caller's (rhythmfight_step), 1: the planner's
    bool quit;             // (rhythmfight_destroy)
    bool abort;            // the job is dropped (a rebase, new targets): the planner leaves it at its next rollout tick
    bool dry;              // a plan is due now: plan until one is queued, whatever the time
    bool in_job;           // the planner is in the job (its rollout ticks may give the turn back)
    bool mid;              // ...and gave it back in the middle (a rollout tick)
    bool async;            // an idle turn (rhythmfight_idle_begin): the planner runs while the caller waits for the display, not for it
    atomic_bool stop;      // ...over: give the turn back at the next rollout tick (rhythmfight_idle_end)
    f64 deadline;          // (now_ms) when this turn's time is spent
    f64 async_t0;
    u32 cancels0;          // the game's act-out counter as the idle turn began (the planner's own cancels aren't the match's)
    jmp_buf top;
} RfCo;

struct RhythmFight {
    RfConfig cfg;
    f64 tpb;
    f64 span;              // the ticks to the next contact the aftermath plans for: tpb, or (list mode) the job's target to the one after
    u32 *tg;               // (list mode) the targets, ascending match ticks; ntg of them
    u32 ntg;
    bool relist;           // new targets: plan again from the live state at the next step
    Sim *scratch;
    size_t basen;
    u8 *base, *nbase;      // the state the next plan starts from (its t0 = base_tick), and the one after the plan being made
    u64 base_gen;          // bumped whenever `base` is written (the checkpoint cache's rollouts are from one base)
    u64 job_cap;           // a plan's search stops past this many rollout ticks: RfGameOps.job_cap, else $RF_JOB_CAP (0: none)
    bool joblog;           // $RF_JOBLOG
    s64 idle_T;            // the last tick an idle turn of 1 ms or more came (the frame's own planning time is then RF_BUDGET_IDLE_MS)
    RfCo *co;              // the planner's thread (NULL: the job runs on the caller's, budget in rollout ticks)
    SimEventSink sink0;    // the scratch's own event sink (put back when a job is dropped mid-rollout)
    RfCkCache *ck;         // rollouts' checkpoints (roll: a script that starts as an earlier one did continues from its state)
    s64 base_tick;
    u64 base_sum;
    bool base_pct, base_pos;   // the patches the base got (the next plan's t0 does them live)
    bool base_valid;
    RfPlan *q;             // the plans ahead: q[(qh + i) % RF_QUEUE], i < qn; q[qh] is the one playing (or due)
    s32 qh, qn;
    bool playing;          // q[qh] has started
    RfJob job;
    u32 rng;
    bool started, repositioned;
    s32 idle_beats;
    u32 frng;              // the filler's own random numbers (the exchanges' draws stay as they were with filler off)
    bool filler;           // filler on (RfConfig.filler resolved)
    s64 rest_beat;         // the target a rest is under way to (its segments continue until RF_REST_LEAD before it)
    struct { u32 F, B; bool ko; s8 winner; s64 known_T; } bl[RF_BLOWS];   // the critical blows (winner -2: not known yet)
    u32 nbl;
    u8 *base0;             // (a blow's percent levels: the base before its patch)
    s32 kind_bag[RFK_COUNT], nbag, bag_i;
    u8 next_attacker;
    u8 recent[3];
    s64 last_beat_idx;     // the newest planned exchange's beat index
    s32 startup[2][M_COUNT];   // the first active hitbox tick of each port's normals from a standing start (-1: none)
    s32 jumpsquat[2];      // ticks from the jump press to the first airborne tick
    f32 dashx[2][RF_DASH_MAX];   // how far each port gets dashing (then running) for k ticks from a standstill
    f32 hopx[2][2][RF_HOP_MAX], hopy[2][2][RF_HOP_MAX];   // a full hop from a standstill drifting forward (k ticks after the press): [0] alone, [1] with
                                                          // a double jump RF_DJ_AT ticks after leaving the ground
    u32 turbo_mark;
    RfStats st;
    RfExchange *ex;
    u32 nex;
    struct { u32 id; f32 lead_ms, amp; } snd[512];   // the hit sounds' leads (rhythmfight_set_sound)
    u32 nsnd;
    s32 cur_ex;            // the exchange the playing plan is (-1 none)
    s64 last_T;            // the last step's tick
    const RfGameOps *g;    // the game's table (bound at the start from the fighters' game; Melee's until then)
    f32 k;                 // canonical units per game unit (the game's unit scale): every position is read times this, written over it
    f32 sk;                // the stage factor: the stage-relative limits (ledge margins, the centre, the reset points) are Final Destination's times this
    char err[96];
};
static void co_join(const RhythmFight *rf);

// a stage-relative limit (Melee units on Final Destination): this conductor's stage's
#define RF_SK(rf, x) ((x) * (rf)->sk)
static f32 px(const RhythmFight *rf, const Entity *e) { return e->posture.pos.x * rf->k; }
static f32 py(const RhythmFight *rf, const Entity *e) { return e->posture.pos.y * rf->k - rf->g->floor_y; }

// --- the clock ------------------------------------------------------------------------------------------------------

// In list mode a "beat" is a target: beat n is the list's n-th tick (RF_FAR past either end).
static s64 list_ge(const RhythmFight *rf, s64 t)   // the first target index whose tick is >= t (ntg: none)
{
    u32 lo = 0, hi = rf->ntg;
    while (lo < hi) {
        const u32 mid = (lo + hi) / 2;
        if ((s64)rf->tg[mid] < t) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static s64 rf_beat_tick(const RhythmFight *rf, s64 n)
{
    if (rf->cfg.list) return n < 0 ? -RF_FAR : n < (s64)rf->ntg ? (s64)rf->tg[n] : RF_FAR;
    return (s64)floor((f64)n * rf->tpb + 0.5);
}
static s64 beat_index_ge(const RhythmFight *rf, s64 t)
{
    if (rf->cfg.list) return list_ge(rf, t);
    s64 n = (s64)floor((f64)t / rf->tpb) - 1;
    if (n < 0) n = 0;
    while (rf_beat_tick(rf, n) < t) n++;
    return n;
}
static s64 beat_index_of(const RhythmFight *rf, s64 t)   // the nearest beat's index
{
    if (rf->cfg.list) {
        const s64 i = list_ge(rf, t);
        if (i >= (s64)rf->ntg) return rf->ntg ? (s64)rf->ntg - 1 : 0;
        return i > 0 && t - (s64)rf->tg[i - 1] < (s64)rf->tg[i] - t ? i - 1 : i;
    }
    s64 n = (s64)floor((f64)t / rf->tpb + 0.5);
    return n < 0 ? 0 : n;
}

bool rhythmfight_beat(const RhythmFight *rf, u64 tick, bool *accent)
{
    co_join(rf);
    if (rf->cfg.list) {
        const s64 i = list_ge(rf, (s64)tick);
        if (accent) *accent = false;
        return i < (s64)rf->ntg && rf->tg[i] == tick;
    }
    s64 n = (s64)floor((f64)tick / rf->tpb + 0.5);
    if (rf_beat_tick(rf, n) != (s64)tick) return false;
    if (accent) *accent = (n & 3) == 0;
    return true;
}

static u32 rnd(RhythmFight *rf)
{
    rf->rng = rf->rng * 1664525u + 1013904223u;
    return rf->rng >> 8;
}
static f32 rnd01(RhythmFight *rf) { return (f32)(rnd(rf) % 1000u) * 0.001F; }

// --- the world ------------------------------------------------------------------------------------------------------

static const Entity *ft(const World *w, s32 port) { return player_active_c(w, port); }
static s32 ft_index(const World *w, s32 port)
{
    const Entity *e = ft(w, port);
    return e ? (s32)(e - w->entities) : -1;
}

// free on the ground in a neutral state (the match's start)
static bool ft_free(const RhythmFight *rf, const World *w, s32 port)
{
    const Entity *e = ft(w, port);
    return e && rf->g->is_free(w, e);
}
// can a new input this tick start an action? (Melee: a free state, a lag status inside its act-out window, a move under Turbo-always)
static bool ft_can_act(const RhythmFight *rf, const World *w, s32 port)
{
    const Entity *e = ft(w, port);
    return e && rf->g->can_act(w, e);
}
static bool ft_alive(const RhythmFight *rf, const World *w, s32 port)
{
    const Entity *e = ft(w, port);
    return e && rf->g->is_alive(e);
}
static bool ft_off(const RhythmFight *rf, const World *w, s32 port, f32 edge)
{
    const Entity *e = ft(w, port);
    return !e || fabsf(px(rf, e)) > edge || py(rf, e) < -8.0F || rf->g->is_dead(e);
}
static bool intangible(const RhythmFight *rf, const Entity *e)
{
    return rf->g->is_intangible ? rf->g->is_intangible(e) : e->hit.body.state == SM_HURT_INTANGIBLE || e->hit.body.timed == SM_HURT_INTANGIBLE;
}
static bool hitbox_active(const Entity *e)
{
    for (s32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF && !(e->hit.hb[i].flags & SM_HBF_GRAB)) return true;
    return false;
}

// the step's contacts between attacker port a and defender port d (the hit log is the last step's)
static u32 scan(const World *w, s32 a, s32 d)
{
    const s32 ia = ft_index(w, a), id = ft_index(w, d);
    u32 f = 0;
    for (u32 i = 0; i < w->hitlog.n && i < SM_HIT_EVENTS; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        const s32 at = ev->owner >= 0 ? ev->owner : ev->attacker, vi = ev->victim;
        switch (ev->kind) {
        case SM_HEV_HIT:
            if (ev->mute) break;
            if (at == ia && vi == id) f |= EV_HIT_AD;
            else if (at == id && vi == ia) f |= EV_HIT_DA;
            break;
        case SM_HEV_SHIELD:
            if (at == ia && vi == id) f |= EV_SHIELD_AD;
            else if (at == id && vi == ia) f |= EV_SHIELD_DA;
            break;
        case SM_HEV_CLANK:
            if ((at == ia && vi == id) || (at == id && vi == ia) || (ev->attacker == ia && vi == id) || (ev->attacker == id && vi == ia)) f |= EV_CLANK;
            break;
        default: break;
        }
    }
    return f;
}

static f64 now_ms(void);
static void co_pass(RfCo *c, s32 to);

static void step_scratch(RhythmFight *rf, const RfScript *sc, s32 i)
{
    RfCo *c = rf->co;
    if (c && c->in_job) {   // (on the planner's thread: the turn back to the caller when its time is spent; a dropped job left here)
        if (c->abort) longjmp(c->top, 1);
        if (!c->dry && (now_ms() > c->deadline || atomic_load_explicit(&c->stop, memory_order_relaxed))) {
            c->mid = true;
            co_pass(c, 0);
            c->mid = false;
            if (c->abort) longjmp(c->top, 1);
        }
    }
    SmPad pads[SESSION_MAX_PLAYERS];
    memset(pads, 0, sizeof pads);
    if (sc && i >= 0 && i < sc->n) memcpy(&pads[0], &sc->p[0][i], sizeof pads[0]), memcpy(&pads[1], &sc->p[1][i], sizeof pads[1]);
    sim_step_pads(rf->scratch, pads, SESSION_MAX_PLAYERS);
    rf->st.rollout_ticks++;
}

// --- scripts: Melee's inputs ------------------------------------------------------------------------------------------

static PadFrame *sp(RfScript *s, s32 port, s32 t)
{
    if (t < 0 || t >= RF_SCRIPT_MAX) return NULL;
    if (t >= s->n) s->n = t + 1;
    return &s->p[port][t];
}
#define SET(port, t, field, val) do { PadFrame *_p = sp(s, (port), (t)); if (_p) _p->field = (val); } while (0)
#define OR(port, t, field, val) do { PadFrame *_p = sp(s, (port), (t)); if (_p) _p->field |= (val); } while (0)

static const s32 kHopK[3] = { 5, 8, 11 };   // an aerial's press, ticks after the short hop's jump press

// the normal's inputs from t0 (port pt, toward dir; face its facing then); returns the tick after its last input
static s32 put_move(RfScript *s, s32 pt, s32 t0, s32 move, s32 mvar, s32 dir, s32 face)
{
    switch (move) {
    case M_JAB: OR(pt, t0, buttons, PAD_A); return t0 + 1;
    case M_FTILT:
        for (s32 i = 0; i < 4; i++) SET(pt, t0 + i, sx, (s8)(dir * 60));
        OR(pt, t0 + 1, buttons, PAD_A);
        return t0 + 4;
    case M_UTILT:
        for (s32 i = 0; i < 5; i++) SET(pt, t0 + i, sy, (s8)(i < 2 ? 35 : 50));
        OR(pt, t0 + 2, buttons, PAD_A);
        return t0 + 5;
    case M_DTILT:
        for (s32 i = 0; i < 8; i++) SET(pt, t0 + i, sy, -70);
        OR(pt, t0 + 4, buttons, PAD_A);
        return t0 + 8;
    case M_FSMASH: SET(pt, t0, cx, (s8)(dir * 127)); return t0 + 1;
    case M_USMASH: SET(pt, t0, cy, 127); return t0 + 1;
    case M_DSMASH: SET(pt, t0, cy, -127); return t0 + 1;
    case M_DASHATK: {
        const s32 ta = 3 + 4 * mvar;
        for (s32 i = 0; i <= ta; i++) SET(pt, t0 + i, sx, (s8)(dir * 127));
        OR(pt, t0 + ta, buttons, PAD_A);
        return t0 + ta + 1;
    }
    default: break;   // the aerials, out of a short hop (mvar 3: already airborne, pressed at once)
    }
    s32 k = 0;
    if (mvar != 3) {
        k = kHopK[mvar % 3];
        OR(pt, t0, buttons, PAD_X);
        for (s32 i = 3; i < k; i++) SET(pt, t0 + i, sx, (s8)(dir * 70));
    }
    switch (move) {
    case M_NAIR: OR(pt, t0 + k, buttons, PAD_A); break;
    case M_FAIR: SET(pt, t0 + k, cx, (s8)(face * 127)); break;
    case M_BAIR: SET(pt, t0 + k, cx, (s8)(-face * 127)); break;
    case M_UAIR: SET(pt, t0 + k, cy, 127); break;
    default: SET(pt, t0 + k, cy, -127); break;
    }
    return t0 + k + 1;
}

// a movement's inputs from t (dir: the direction it goes, +-1); returns the tick after it
static s32 put_movement(RhythmFight *rf, RfScript *s, s32 pt, s32 t, s32 mov, s32 mlen, s32 dir)
{
    switch (mov) {
    case MV_WALK:
        for (s32 i = 0; i < mlen; i++) SET(pt, t + i, sx, (s8)(dir * 55));
        return t + mlen;
    case MV_DASH:   // (a long one runs)
        for (s32 i = 0; i < mlen; i++) SET(pt, t + i, sx, (s8)(dir * 127));
        return t + mlen;
    case MV_WAVEDASH: {   // a jump, the air dodge down and along on its first airborne tick: a slide
        if (!rf->g->air_dodge) {   // (no air dodge in the game: a short dash that way instead, the facing turned with it; put_act)
            for (s32 i = 0; i < 6; i++) SET(pt, t + i, sx, (s8)(dir * 127));
            return t + 6;
        }
        const s32 js = rf->jumpsquat[pt] > 0 ? rf->jumpsquat[pt] : 4;
        OR(pt, t, buttons, PAD_X);
        for (s32 i = 1; i <= js; i++) {
            SET(pt, t + i, sx, (s8)(dir * 90));
            SET(pt, t + i, sy, -90);
        }
        OR(pt, t + js, buttons, PAD_L);
        return t + js + 2;
    }
    case MV_JUMP: {   // a full hop drifting `dir` (the move after it is an aerial pressed in the air)
        const s32 js = rf->jumpsquat[pt] > 0 ? rf->jumpsquat[pt] : 4;
        for (s32 i = 0; i <= js + 1; i++) OR(pt, t + i, buttons, PAD_X);
        for (s32 i = js; i < mlen; i++) SET(pt, t + i, sx, (s8)(dir * 100));
        return t + (mlen > js + 2 ? mlen : js + 2);
    }
    default: return t;
    }
}

// MV_AIR from tick t (md: the drift's direction, 0 none): a short or full hop first (hop), the stick held toward md, the double jump at dj (the
// stick toward md: a forward or backward jump), a fast fall at ff (the stick flicked down for 2 ticks); the aerial at t + mlen. Returns that tick.
static s32 put_air(RhythmFight *rf, RfScript *s, s32 pt, s32 t, const RfAct *c, s32 md)
{
    const s32 js = rf->jumpsquat[pt] > 0 ? rf->jumpsquat[pt] : 4;
    s32 d0 = 0;
    if (c->hop == 1) {
        OR(pt, t, buttons, PAD_X);
        d0 = js;
    } else if (c->hop == 2) {
        for (s32 i = 0; i <= js + 1; i++) OR(pt, t + i, buttons, PAD_X);
        d0 = js;
    }
    if (md)
        for (s32 i = d0; i < c->mlen; i++) SET(pt, t + i, sx, (s8)(md * 100));
    if (c->dj) OR(pt, t + c->dj, buttons, PAD_X);
    if (c->ff && c->ff + 1 < c->mlen)
        for (s32 i = c->ff; i < c->ff + 2; i++) SET(pt, t + i, sy, -127);
    return t + c->mlen;
}

// one fighter's act from tick j: a standing turn, the movement, the gap, the normal. dir: toward the other fighter; face: its facing
static void put_act(RhythmFight *rf, RfScript *s, s32 pt, const RfAct *c, s32 j, s32 dir, s32 face)
{
    s32 t = j;
    if (c->mov == MV_AIR) {   // (the facing stays: the aerial's direction is the c-stick's, against the facing it has)
        if (c->hop && c->mvar) {   // (a running jump: a dash toward the other first)
            t = put_movement(rf, s, pt, t, MV_DASH, c->mvar, dir);
            face = dir;
        }
        t = put_air(rf, s, pt, t, c, dir * c->mdir);
        if (c->move != M_NONE) put_move(s, pt, t, c->move, 3, dir, face);
        return;
    }
    if (c->turn) {   // a standing turn: the stick back, not far enough for a dash
        for (s32 i = 0; i < 2; i++) SET(pt, t + i, sx, (s8)(dir * 45));
        t += 12;
        face = dir;
    }
    if (c->mov != MV_NONE) {
        const s32 md = dir * c->mdir;
        t = put_movement(rf, s, pt, t, c->mov, c->mlen, md);
        if (c->mov == MV_DASH || c->mov == MV_WALK || (c->mov == MV_WAVEDASH && !rf->g->air_dodge)) face = md;
        t += c->gap;
    }
    if (c->move != M_NONE) put_move(s, pt, t, c->move, c->mov == MV_JUMP ? 3 : c->mvar, dir, face);
}

// --- rollouts --------------------------------------------------------------------------------------------------------

static s32 ev_bit_index(u32 bit)
{
    for (s32 i = 0; i < 5; i++)
        if (bit == (1u << i)) return i;
    return 0;
}

// --- the checkpoint cache (RfCkCache) ---------------------------------------------------------------------------------------------

static u64 ck_word(const PadFrame *a, const PadFrame *b)
{
    u64 x, y;
    memcpy(&x, a, 8), memcpy(&y, b, 8);
    return x * 0x9E3779B97F4A7C15ull ^ (y + 0x632BE59BD9B4E019ull + (x << 6) + (x >> 2));
}
static const PadFrame kNoPad;
static const PadFrame *ck_pad(const RfScript *sc, s32 pt, s32 i) { return sc && i < sc->n ? &sc->p[pt][i] : &kNoPad; }

static RfCkCache *ck_new(size_t n)
{
    RfCkCache *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->off = false;
    for (s32 i = 0; i < RF_CK_STATES && !c->off; i++) {
        c->st[i].rec = -1;
        if (!(c->st[i].buf = malloc(n))) c->off = true;
    }
    return c;
}
static void ck_free(RfCkCache *c)
{
    if (!c) return;
    for (s32 i = 0; i < RF_CK_STATES; i++) free(c->st[i].buf);
    free(c);
}
static void ck_drop_rec(RfCkCache *c, s32 r)
{
    c->rec[r].gen = 0, c->rec[r].n = 0;
    for (s32 i = 0; i < RF_CK_STATES; i++)
        if (c->st[i].rec == r) c->st[i].rec = -1;
}
// a state slot for rollout r's tick (the least recently used one, never one of `keep`'s)
static void ck_save(RhythmFight *rf, s32 r, s32 tick)
{
    RfCkCache *c = rf->ck;
    s32 v = -1;
    for (s32 i = 0; i < RF_CK_STATES; i++) {
        const RfCkState *k = &c->st[i];
        if (k->rec >= 0 && c->rec[k->rec].gen == rf->base_gen && k->rec == r && k->tick == tick) return;
        const bool dead = k->rec < 0 || c->rec[k->rec].gen != rf->base_gen;
        if (dead) { v = i; break; }
        if (v < 0 || k->used < c->st[v].used) v = i;
    }
    sim_save(rf->scratch, c->st[v].buf);
    c->st[v].rec = r, c->st[v].tick = tick, c->st[v].used = ++c->clock;
    rf->st.ck_saves++;
}

// The rollout's start: the remembered rollout (this base's) whose pads equal sc's for the most ticks and its latest state within them (at
// most `lim` ticks: the state this rollout ends in is then the one it would have). Its observations go into the new record `*rec` (a free
// slot, or the least recently used rollout other than the one started from). Returns the ticks skipped (0: the base, loaded); *from is the
// ticks the two scripts agree on (where this one parts from it).
static void ck_load_base(RhythmFight *rf)
{
    sim_load(rf->scratch, rf->base);
    RfCkCache *c = rf->ck;
    if (c && c->bgen != rf->base_gen) {
        c->bgen = rf->base_gen;
        for (s32 pt = 0; pt < 2; pt++) c->bx[pt] = ft(&rf->scratch->world, pt) ? px(rf, ft(&rf->scratch->world, pt)) : 0.0F;
    }
}
static s32 ck_begin(RhythmFight *rf, const RfScript *sc, s32 lim, s32 cmax, s32 *rec, s32 *from)
{
    RfCkCache *c = rf->ck;
    *rec = -1, *from = 0;
    if (!c || c->off || lim <= 0) {
        ck_load_base(rf);
        return 0;
    }
    if (cmax > lim) cmax = lim;
    if (c->bgen != rf->base_gen) cmax = 0;   // (the base not loaded yet this time: its fighters' x not known)
    if (lim > RF_SCRIPT_MAX) lim = RF_SCRIPT_MAX;
    static u64 w[RF_SCRIPT_MAX];
    for (s32 i = 0; i < lim; i++) w[i] = ck_word(ck_pad(sc, 0, i), ck_pad(sc, 1, i));
    s32 best = -1, bt = 0, bl = 0;   // (the state slot, its tick; the longest agreement)
    for (s32 r = 0; r < RF_CK_RECS; r++) {
        const RfCkRec *e = &c->rec[r];
        if (e->gen != rf->base_gen || !e->n) continue;
        const s32 m = e->n < lim ? e->n : lim;
        s32 l = 0;
        while (l < m && e->pad[l] == w[l] && !memcmp(&e->p[0][l], ck_pad(sc, 0, l), 8) && !memcmp(&e->p[1][l], ck_pad(sc, 1, l), 8)) l++;
        if (l > bl) bl = l;
        if (l < RF_CK_MIN) continue;
        for (s32 i = 0; i < RF_CK_STATES; i++)
            if (c->st[i].rec == r && c->st[i].tick <= l && c->st[i].tick <= cmax && c->st[i].tick > bt) best = i, bt = c->st[i].tick;
    }
    *from = bl;
    const s32 src = best >= 0 ? c->st[best].rec : -1;
    s32 v = -1;   // (the new record)
    for (s32 r = 0; r < RF_CK_RECS; r++) {
        if (r == src) continue;
        if (c->rec[r].gen != rf->base_gen) { v = r; break; }
        if (v < 0 || c->rec[r].used < c->rec[v].used) v = r;
    }
    ck_drop_rec(c, v);
    RfCkRec *e = &c->rec[v];
    e->gen = rf->base_gen, e->used = ++c->clock, e->n = 0;
    for (s32 i = 0; i < lim; i++) e->pad[i] = w[i], e->p[0][i] = *ck_pad(sc, 0, i), e->p[1][i] = *ck_pad(sc, 1, i);
    *rec = v;
    if (best < 0 || bt < RF_CK_MIN) {
        ck_load_base(rf);
        return 0;
    }
    memcpy(e->obs, c->rec[src].obs, sizeof e->obs[0] * (size_t)bt);
    for (s32 pt = 0; pt < 2; pt++) memcpy(e->x[pt], c->rec[src].x[pt], sizeof e->x[0][0] * (size_t)bt);
    e->n = bt;
    c->rec[src].used = c->st[best].used = ++c->clock;
    sim_load(rf->scratch, c->st[best].buf);
    rf->st.ck_loads++;
    rf->st.ck_skipped += (u64)bt;
    rf->st.rollout_ticks += (u64)bt;   // (counted as stepped: the planning budget is the same with or without the cache)
    return bt;
}

// the stepped tick's observations into record e's tick i (when there is one; i past its end: not kept), and for the caller
static u16 ck_obs(const RhythmFight *rf, const World *w, RfCkRec *e, s32 i)
{
    const Entity *e0 = ft(w, 0), *e1 = ft(w, 1);
    u16 o = (u16)scan(w, 0, 1);
    if (intangible(rf, e0)) o |= CKO_INT0;
    if (intangible(rf, e1)) o |= CKO_INT1;
    if (hitbox_active(e0)) o |= CKO_ACT0;
    if (hitbox_active(e1)) o |= CKO_ACT1;
    if (ft_off(rf, w, 0, RF_SK(rf, 80.0F)) || ft_off(rf, w, 1, RF_SK(rf, 80.0F))) o |= CKO_OFF;
    if (ft_alive(rf, w, 0)) o |= CKO_LIVE0;
    if (ft_alive(rf, w, 1)) o |= CKO_LIVE1;
    if (!e0 || py(rf, e0) < -8.0F || rf->g->is_dead(e0)) o |= CKO_LOW0;
    if (!e1 || py(rf, e1) < -8.0F || rf->g->is_dead(e1)) o |= CKO_LOW1;
    if (e && i < RF_SCRIPT_MAX && i == e->n) {
        e->obs[i] = o, e->x[0][i] = e0 ? px(rf, e0) : 0.0F, e->x[1][i] = e1 ? px(rf, e1) : 0.0F;
        e->n = i + 1;
    }
    return o;
}
// scan(w, a, d) from scan(w, 0, 1)'s bits: the attacker's and the defender's roles swapped when a is port 1
static u32 ck_scan(u16 o, s32 a)
{
    const u32 f = o & CKO_SCAN;
    if (!a) return f;
    return (f & EV_CLANK) | (f & EV_HIT_AD ? EV_HIT_DA : 0) | (f & EV_HIT_DA ? EV_HIT_AD : 0) | (f & EV_SHIELD_AD ? EV_SHIELD_DA : 0) | (f & EV_SHIELD_DA ? EV_SHIELD_AD : 0);
}

// roll the script out from the base for n ticks (stopping after `stop` when it is >= 0): the first tick of each contact, the defender at `target`
static void roll(RhythmFight *rf, const RfScript *sc, s32 n, s32 a, s64 target, s64 stop, RfRoll *r)
{
    const s32 d = 1 - a;
    for (s32 k = 0; k < 5; k++) r->first[k] = -1;
    r->any = -1;
    r->d_intangible = r->a_active = false;
    r->ok = true;
    r->near = 1e9F, r->near_t = -1;
    s32 lim = n;   // (the ticks this rollout steps at most)
    if (stop >= 0 && stop - rf->base_tick + 1 < lim) lim = (s32)(stop - rf->base_tick + 1);
    s32 rec = -1, from = 0;
    const s32 i0 = ck_begin(rf, sc, lim, lim, &rec, &from);
    RfCkRec *e = rec >= 0 ? &rf->ck->rec[rec] : NULL;
    rf->st.rollouts++;
    const World *w = &rf->scratch->world;
    for (s32 i = 0; i < n; i++) {
        const s64 t = rf->base_tick + i;   // (the step that runs with World.tick == t)
        u16 o;
        if (i < i0) o = e->obs[i];
        else {
            step_scratch(rf, sc, i);
            o = ck_obs(rf, w, e, i);
            if (e && i + 1 < lim && ((i + 1) % RF_CK_STRIDE == 0 || (i + 1 == from && from > i0 + RF_CK_MIN))) ck_save(rf, rec, i + 1);
        }
        const u32 f = ck_scan(o, a);
        for (u32 b = 1; b <= EV_SHIELD_DA; b <<= 1)
            if ((f & b) && r->first[ev_bit_index(b)] < 0) r->first[ev_bit_index(b)] = t;
        if (f && r->any < 0) r->any = t;
        if (t == target) {
            r->d_intangible = (o & (d ? CKO_INT1 : CKO_INT0)) != 0;
            r->a_active = (o & (a ? CKO_ACT1 : CKO_ACT0)) != 0;
        }
        if (o & CKO_OFF) {
            r->ok = false;
            return;
        }
        if (stop >= 0 && t >= stop) return;
    }
}
#define FIRST(r, bit) ((r)->first[ev_bit_index(bit)])

// --- the base: when each fighter can act ---------------------------------------------------------------------------------

// a fighter airborne when it can first act gets down at once: an air dodge straight down on that tick (a waveland), so its landing lag (which
// the act-out rule cuts) comes soon and a grounded approach can start
static void put_pre(const RfJob *j, RfScript *s, s32 pt)
{
    if (j->pre[pt] < 0) return;
    OR(pt, j->pre[pt], buttons, PAD_L);
    SET(pt, j->pre[pt], sy, -127);
}

// with the wavelands at pre[], the first tick each fighter can act on the ground (out[]); with `pos`, where it is then (into the job)
static void probe_ground(RhythmFight *rf, RfJob *j, s32 out[2], bool pos)
{
    static RfScript pre;
    memset(&pre, 0, sizeof pre);
    put_pre(j, &pre, 0), put_pre(j, &pre, 1);
    sim_load(rf->scratch, rf->base);
    const World *w = &rf->scratch->world;
    const s32 lim = RF_READY_MAX + 30;
    out[0] = out[1] = -1;
    for (s32 i = 0; i < lim && (pos || out[0] < 0 || out[1] < 0); i++) {
        if (pos)
            for (s32 pt = 0; pt < 2; pt++) j->tx[pt][i < RF_TRAJ ? i : RF_TRAJ - 1] = px(rf, ft(w, pt)), j->ty[pt][i < RF_TRAJ ? i : RF_TRAJ - 1] = py(rf, ft(w, pt));
        for (s32 pt = 0; pt < 2; pt++)
            if (out[pt] < 0 && i >= j->ready[pt] && i > j->pre[pt] && ft(w, pt)->situation == SM_GROUND && ft_can_act(rf, w, pt)) {
                out[pt] = i;
                if (pos) j->rx[pt] = px(rf, ft(w, pt)), j->rface[pt] = (s8)(ft(w, pt)->posture.facing >= 0 ? 1 : -1);
            }
        if (out[0] >= 0 && out[1] >= 0 && !pos) break;
        step_scratch(rf, &pre, i);
    }
    for (s32 pt = 0; pt < 2; pt++)
        if (out[pt] < 0) {   // (never on the ground in time: plan from the probe's end)
            out[pt] = lim;
            if (pos) j->rx[pt] = px(rf, ft(w, pt)), j->rface[pt] = (s8)(ft(w, pt)->posture.facing >= 0 ? 1 : -1);
        }
}

// both fighters from the base: the first tick each can act on a new input (in the air or on the ground); an airborne one's waveland on that tick
// or at the top of its flight (whichever lands it sooner: a waveland while the knockback still carries it up ends in a helpless fall); then the
// first tick each can act on the ground, and where it is then (the grounded approaches start there)
static void probe_ready(RhythmFight *rf, RfJob *j)
{
    sim_load(rf->scratch, rf->base);
    const World *w = &rf->scratch->world;
    s32 apex[2] = { -1, -1 };
    f32 yl[2] = { py(rf, ft(w, 0)), py(rf, ft(w, 1)) };
    j->ready[0] = j->ready[1] = -1;
    for (s32 i = 0; i < RF_READY_MAX + 30; i++) {
        bool more = i < RF_TRAJ;
        if (i < RF_TRAJ)
            for (s32 pt = 0; pt < 2; pt++) j->fx[pt][i] = px(rf, ft(w, pt)), j->fy[pt][i] = py(rf, ft(w, pt));
        for (s32 pt = 0; pt < 2; pt++) {
            const Entity *e = ft(w, pt);
            if (j->ready[pt] < 0 && i < RF_READY_MAX && ft_can_act(rf, w, pt)) j->ready[pt] = i, j->rair[pt] = e->situation != SM_GROUND;
            if (j->ready[pt] >= 0 && j->rair[pt] && apex[pt] < 0 && i > j->ready[pt] && py(rf, e) <= yl[pt]) apex[pt] = i;
            yl[pt] = py(rf, e);
            if (j->ready[pt] < 0 ? i < RF_READY_MAX : (j->rair[pt] && apex[pt] < 0)) more = true;
        }
        if (!more) break;
        step_scratch(rf, NULL, 0);
    }
    for (s32 pt = 0; pt < 2; pt++) {
        if (j->ready[pt] < 0) j->ready[pt] = RF_READY_MAX, j->rair[pt] = ft(w, pt)->situation != SM_GROUND;
        j->pre[pt] = j->rair[pt] && j->ready[pt] < RF_READY_MAX ? j->ready[pt] : -1;
    }
    s32 g0[2], g1[2];
    probe_ground(rf, j, g0, false);
    if ((apex[0] > j->ready[0] && j->pre[0] >= 0) || (apex[1] > j->ready[1] && j->pre[1] >= 0)) {
        const s32 p0[2] = { j->pre[0], j->pre[1] };
        for (s32 pt = 0; pt < 2; pt++)
            if (j->pre[pt] >= 0 && apex[pt] > j->ready[pt]) j->pre[pt] = apex[pt];
        probe_ground(rf, j, g1, false);
        for (s32 pt = 0; pt < 2; pt++)
            if (g0[pt] <= g1[pt]) j->pre[pt] = p0[pt];
    }
    probe_ground(rf, j, j->gready, true);
}

// --- candidates ------------------------------------------------------------------------------------------------------------

static s32 dir_to(const RfJob *j, s32 from) { return j->rx[1 - from] >= j->rx[from] ? 1 : -1; }

static void add_cand(RhythmFight *rf, RfJob *j, RfAct a, f32 bonus, f32 *score)
{
    if (j->nc >= RF_MAX_CANDS) return;
    s32 rep = 0;
    for (s32 i = 0; i < 3; i++) rep += a.move != M_NONE && rf->recent[i] == a.move;
    score[j->nc] = rnd01(rf) - (f32)rep * 0.6F + bonus + (aerial_move(a.move) ? rf->cfg.aerial_bias : 0.0F);
    if (j->blow >= 0) {   // a critical blow: the strongest moves first (the smashes, then the strong aerials, the dash attack and the forward tilt)
        static const f32 kPower[M_COUNT] = { [M_FSMASH] = 6.0F, [M_USMASH] = 5.5F, [M_DSMASH] = 5.5F, [M_FAIR] = 3.0F, [M_BAIR] = 3.0F, [M_UAIR] = 2.0F,
                                             [M_DASHATK] = 2.5F, [M_FTILT] = 2.0F, [M_DAIR] = 1.5F, [M_UTILT] = 1.0F };
        score[j->nc] = (a.move < M_COUNT ? kPower[a.move] : 0.0F) + rnd01(rf) * 0.5F;
    }
    j->c[j->nc++] = a;
}

static s32 clampi(s32 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : v; }
// an aerial's startup pressed in the air: its measured startup from a standstill less the short hop's press (kHopK[0])
static s32 air_startup(const RhythmFight *rf, s32 pt, s32 m) { return rf->startup[pt][m] < 0 ? -1 : rf->startup[pt][m] - kHopK[0] > 1 ? rf->startup[pt][m] - kHopK[0] : 1; }

// The air candidates (research/ui/rhythm_fight.md §9): aerials meeting the other fighter in the air on the target tick. The defender's flight
// is its path left alone (fx, fy: a launched fighter's knockback, no waveland). An airborne attacker drifts toward it, double jumps up to it or
// fast falls onto it, and presses the aerial its side calls for (up air above, down air below, forward / back air level, neutral air any); a
// grounded one jumps (full hop, a double jump on the way up from the measured jump tables, a running jump when the way is long) so that it is
// at the defender's height on the target, and the aerial comes out there.
static void add_air_cands(RhythmFight *rf, RfJob *j, f32 *score)
{
    const s32 a = j->attacker, d = 1 - a;
    const s32 T = clampi((s32)(j->target - rf->base_tick), 0, RF_TRAJ - 1);
    const f32 xd = j->fx[d][T], yd = j->fy[d][T];
    const s32 dtoward = dir_to(j, a);   // (MV_AIR's mdir is relative to this)
    if (j->rair[a]) {   // airborne: the act starts at its ready tick, from where it is
        const f32 xa = j->fx[a][T], ya = j->fy[a][T], dy = yd - ya;
        const s32 side = xd >= xa ? 1 : -1, md = side == dtoward ? 1 : -1;
        const u8 level = side == j->rface[a] ? M_FAIR : M_BAIR;
        const u8 mv[2] = { dy > 10.0F ? M_UAIR : dy < -10.0F ? M_DAIR : level, M_NAIR };
        // (the press is fixed by the target and the start searched (fit_air): what differs is the drift (toward, none, away) and a double
        // jump or a fast fall at the start)
        for (s32 dr = 1; dr >= -1; dr--)
            for (s32 m = 0; m < 2; m++) {
                const f32 b = 0.5F - (dr != 1 ? 0.15F : 0.0F);
                add_cand(rf, j, (RfAct){ MV_AIR, 8, (s8)(md * dr), mv[m], 3, 0, 0, 0, 0, 0 }, b, score);
                if (dy > 4.0F) add_cand(rf, j, (RfAct){ MV_AIR, 10, (s8)(md * dr), m ? M_NAIR : (dy > 14.0F ? M_UAIR : level), 3, 0, 0, 0, 1, 0 }, b, score);   // (a double jump up to it)
                if (dy < -4.0F) add_cand(rf, j, (RfAct){ MV_AIR, 10, (s8)(md * dr), m ? M_NAIR : M_DAIR, 3, 0, 0, 0, 0, 1 }, b - 0.1F, score);        // (a fast fall onto it)
            }
    }
    if ((yd < 6.0F && !j->rair[d]) || (j->rair[a] && j->gready[a] > 20)) return;   // (the rest: a grounded attacker meeting an airborne defender)
    const f32 way = fabsf(xd - j->rx[a]);
    const s32 side = xd >= j->rx[a] ? 1 : -1;
    if (side != dtoward && way > 6.0F) return;
    const s32 js = rf->jumpsquat[a] > 0 ? rf->jumpsquat[a] : 4;
    static const struct { u8 move; f32 under, reach; } kM[] = { { M_UAIR, 12.0F, 6.0F }, { M_NAIR, 4.0F, 8.0F }, { M_FAIR, 3.0F, 12.0F }, { M_DAIR, -6.0F, 5.0F } };
    for (size_t mi = 0; mi < sizeof kM / sizeof kM[0]; mi++) {
        const s32 su = air_startup(rf, a, kM[mi].move);
        if (su < 0) continue;
        const f32 want = yd - kM[mi].under;   // (the attacker's height at the contact)
        if (want < 4.0F) continue;
        for (s32 v = 0; v < 2; v++) {
            s32 kc = -1;   // the contact's tick after the jump press: the table's first tick at that height, on the way up or at the top
            f32 best = 1e9F;
            for (s32 k = js + 2 + su; k < RF_HOP_MAX; k++) {
                const f32 e = fabsf(rf->hopy[a][v][k] - want);
                if (e < best) best = e, kc = k;
                if (rf->hopy[a][v][k] < rf->hopy[a][v][k - 1] && rf->hopy[a][v][k] < want) break;   // (past the top and falling below it)
            }
            if (kc < 0 || best > 10.0F || (v && kc - su <= js + RF_DJ_AT)) continue;
            // the way: drifting covers hopx; a longer one starts with a dash (its momentum carries into the jump); a short one doesn't drift
            const f32 need = way - kM[mi].reach;
            u8 dash = 0;
            if (need > rf->hopx[a][v][kc] + 4.0F) {
                s32 L = 1;
                while (L < RF_DASH_MAX && rf->dashx[a][L - 1] + rf->hopx[a][v][kc] * 1.3F < need) L++;
                dash = (u8)L;
            }
            const s8 md = need < rf->hopx[a][v][kc] * 0.4F ? 0 : 1;
            const f32 bonus = 0.7F - (f32)v * 0.1F + (kM[mi].move == M_DAIR ? -0.2F : 0.0F);
            add_cand(rf, j, (RfAct){ MV_AIR, (u8)(kc - su), md, kM[mi].move, dash, 0, 0, 2, (u8)(v ? js + RF_DJ_AT : 0), 0 }, bonus, score);
            if (!v && kc - su - 3 > js) add_cand(rf, j, (RfAct){ MV_AIR, (u8)(kc - su - 3), md, kM[mi].move, dash, 0, 0, 2, 0, 0 }, bonus - 0.2F, score);
        }
    }
    if (yd < 24.0F && way < 30.0F)   // (low: a short hop and an aerial)
        for (s32 k = 0; k < 2; k++) add_cand(rf, j, (RfAct){ MV_AIR, (u8)(js + 2 + 3 * k), 1, yd > 12.0F ? M_UAIR : M_NAIR, 0, 0, 0, 1, 0, 0 }, 0.4F, score);
}

// the attacker's candidates, by the distance at its ready tick: the normals where it stands (a turn first when the defender is behind), short-hop
// aerials, dashes / walks / wavedashes of the lengths the distance wants into the normals that come out of them, a wavedash back when it's too
// close; ordered by a variety score (recent moves count against, movement for when there's ground to cover)
static void build_cands(RhythmFight *rf, RfJob *j)
{
    f32 score[RF_MAX_CANDS];
    j->nc = j->ci = 0;
    const s32 a = j->attacker, d = 1 - a;
    const f32 dx = j->rx[d] - j->rx[a], D = fabsf(dx);
    const s32 dir = dx >= 0.0F ? 1 : -1, behind = j->rface[a] != dir;
    const bool clank = j->kind == RFK_CLANK;   // (Melee clanks grounded hitboxes only)
    const f32 mvb = D > 18.0F ? 0.5F : 0.0F;
    if (j->rair[a] && !clank) {   // already airborne: an aerial at once
        add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, M_NAIR, 3, 0, 0, 0, 0, 0 }, 0.4F, score);
        add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, behind ? M_BAIR : M_FAIR, 3, 0, 0, 0, 0, 0 }, 0.4F, score);
        add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, M_DAIR, 3, 0, 0, 0, 0, 0 }, 0.2F, score);
    }
    if (D < 30.0F) {
        static const u8 stand[] = { M_JAB, M_FTILT, M_UTILT, M_DTILT, M_FSMASH, M_USMASH, M_DSMASH };
        for (size_t i = 0; i < sizeof stand; i++) {
            const bool sym = stand[i] == M_UTILT || stand[i] == M_USMASH || stand[i] == M_DSMASH;   // (they hit both sides: no turn)
            add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, stand[i], 0, 0, (u8)(behind && !sym), 0, 0, 0 }, 0.0F, score);
        }
        if (!clank)
            for (s32 m = 0; m < 2; m++) {
                add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, M_NAIR, (u8)m, 0, 0, 0, 0, 0 }, 0.2F, score);
                add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, behind ? M_BAIR : M_FAIR, (u8)m, 0, 0, 0, 0, 0 }, 0.2F, score);
                add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, M_DAIR, (u8)m, 0, 0, 0, 0, 0 }, 0.1F, score);
            }
    }
    if (j->rair[d] && !clank && D < 45.0F)   // the defender in the air: a juggle (a hop and an up or neutral aerial; a full hop and an up aerial)
        for (s32 m = 0; m < 3; m++) {
            add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, M_UAIR, (u8)m, 0, 0, 0, 0, 0 }, 0.3F, score);
            add_cand(rf, j, (RfAct){ MV_JUMP, (u8)(8 + 5 * m), 1, M_UAIR, 0, 0, 0, 0, 0, 0 }, 0.3F, score);
            add_cand(rf, j, (RfAct){ MV_JUMP, (u8)(8 + 5 * m), 1, M_NAIR, 0, 0, 0, 0, 0, 0 }, 0.2F, score);
            if (D > 12.0F) add_cand(rf, j, (RfAct){ MV_DASH, (u8)(D / 2.0F * (0.6F + 0.3F * (f32)m)), 1, M_USMASH, 0, 0, 0, 0, 0, 0 }, 0.2F, score);
        }
    if (D < 12.0F)   // too close: a wavedash back (the facing stays), then a normal
        for (s32 k = 0; k < 3; k++) {
            static const u8 mv[3] = { M_FTILT, M_FSMASH, M_DTILT };
            if (!behind) add_cand(rf, j, (RfAct){ MV_WAVEDASH, 0, -1, mv[k], 0, 0, 0, 0, 0, 0 }, 0.5F, score);
        }
    for (s32 k = 0; k < 4; k++) add_cand(rf, j, (RfAct){ MV_NONE, 0, 1, M_DASHATK, (u8)k, 0, 0, 0, 0, 0 }, 0.2F, score);
    static const u8 dashes[] = { 3, 5, 8, 11, 14, 18, 23, 28, 34 };
    for (size_t k = 0; k < sizeof dashes; k++) {
        if ((f32)dashes[k] * 1.5F > D + 8.0F) break;
        const u8 L = dashes[k];
        add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_FTILT, 0, 3, 0, 0, 0, 0 }, mvb, score);
        add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_DTILT, 0, 3, 0, 0, 0, 0 }, mvb, score);
        add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_FSMASH, 0, 0, 0, 0, 0, 0 }, mvb, score);
        add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_JAB, 0, 4, 0, 0, 0, 0 }, mvb, score);
        add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_USMASH, 0, 0, 0, 0, 0, 0 }, mvb - 0.2F, score);
        if (!clank) add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_NAIR, 1, 0, 0, 0, 0, 0 }, mvb, score), add_cand(rf, j, (RfAct){ MV_DASH, L, 1, M_FAIR, 1, 0, 0, 0, 0, 0 }, mvb, score);
    }
    if (D > 10.0F && D < 50.0F)
        for (s32 k = 0; k < 4; k++) {
            static const u8 mv[4] = { M_JAB, M_FTILT, M_DTILT, M_FSMASH };
            add_cand(rf, j, (RfAct){ MV_WAVEDASH, 0, 1, mv[k], 0, (u8)(k & 1), 0, 0, 0, 0 }, mvb + 0.2F, score);
        }
    if (D > 14.0F && D < 40.0F)
        for (s32 k = 0; k < 2; k++) add_cand(rf, j, (RfAct){ MV_WALK, (u8)(6 + 6 * k), 1, k ? M_FTILT : M_JAB, 0, 0, 0, 0, 0, 0 }, mvb - 0.1F, score);
    if (!clank && D > 20.0F && D < 60.0F) {   // a full hop across, an aerial on the way down
        static const u8 hl[] = { 12, 16, 20 };
        for (size_t k = 0; k < sizeof hl; k++) add_cand(rf, j, (RfAct){ MV_JUMP, hl[k], 1, k & 1 ? M_FAIR : M_NAIR, 0, 0, 0, 0, 0, 0 }, mvb, score);
    }
    // targeted dashes: the length that covers the way to where the defender will be at the target (its predicted path), less the move's reach
    {
        static const struct { u8 move; f32 reach; s32 gap; } kT[] = {
            { M_FTILT, 13.0F, 3 }, { M_DTILT, 13.0F, 3 }, { M_JAB, 9.0F, 4 }, { M_FSMASH, 15.0F, 0 }, { M_USMASH, 6.0F, 0 }, { M_UTILT, 7.0F, 3 },
        };
        const s32 T = (s32)(j->target - rf->base_tick);
        const f32 xd = j->tx[d][T < RF_TRAJ ? (T < 0 ? 0 : T) : RF_TRAJ - 1], yd = j->ty[d][T < RF_TRAJ ? (T < 0 ? 0 : T) : RF_TRAJ - 1];
        const f32 way = fabsf(xd - j->rx[a]);
        const s32 tdir = xd >= j->rx[a] ? 1 : -1;
        for (size_t k = 0; k < sizeof kT / sizeof kT[0]; k++) {
            const bool up = kT[k].move == M_USMASH || kT[k].move == M_UTILT;
            if (yd > 3.0F && !up) continue;   // (the defender in the air there: the moves that hit upward)
            if (clank && !grounded_move(kT[k].move)) continue;
            const f32 X = way - kT[k].reach;
            if (X <= 1.0F || tdir != dir) continue;
            s32 L = 1;
            while (L < RF_DASH_MAX && rf->dashx[a][L - 1] < X) L++;
            for (s32 dl = -2; dl <= 2; dl += 2)
                if (L + dl >= 2) add_cand(rf, j, (RfAct){ MV_DASH, (u8)(L + dl), 1, kT[k].move, 0, (u8)kT[k].gap, 0, 0, 0, 0 }, 0.6F + (yd > 3.0F ? 0.3F : 0.0F), score);
        }
        if (yd > 3.0F && !clank) {   // a full hop under it and an up aerial
            s32 L = 1;
            while (L < RF_DASH_MAX && rf->dashx[a][L - 1] < way - 4.0F) L++;
            for (s32 m = 0; m < 2; m++) add_cand(rf, j, (RfAct){ MV_JUMP, (u8)(6 + 6 * m), 1, M_UAIR, 0, 0, 0, 0, 0, 0 }, 0.4F, score);
        }
    }
    if (!clank) add_air_cands(rf, j, score);
    for (s32 i = 1; i < j->nc; i++)   // the score, best first
        for (s32 k = i; k > 0 && score[k] > score[k - 1]; k--) {
            const f32 ts = score[k];
            score[k] = score[k - 1], score[k - 1] = ts;
            const RfAct tc = j->c[k];
            j->c[k] = j->c[k - 1], j->c[k - 1] = tc;
        }
}

// the defender's movements while the attack comes: toward the stage's centre when it's out by an edge, closer when far, apart when on top of each
// other, otherwise a mix; a trade or clank wants it facing the attacker (a short walk toward turns it)
static void build_dms(RhythmFight *rf, RfJob *j)
{
    const s32 a = j->attacker, d = 1 - a;
    const f32 dx = j->rx[a] - j->rx[d], D = fabsf(dx);
    const s32 toward = dx >= 0.0F ? 1 : -1, centre = j->rx[d] > 0.0F ? -1 : 1, cdir = centre == toward ? 1 : -1;
    j->ndm = j->di = 0;
#define DM(m, l, dr) (j->dms[j->ndm++] = (RfAct){ (m), (l), (s8)(dr), M_NONE, 0, 0, 0, 0, 0, 0 })
    if (j->rair[d] && j->ready[d] < RF_READY_MAX) {   // airborne when it can act: stay in the air (a fast fall from the top, toward the attacker) or come down
        s32 apex = j->ready[d] + 1;                    // (a waveland, below); a double jump toward it when it's high
        while (apex + 1 < RF_TRAJ && j->fy[d][apex + 1] >= j->fy[d][apex]) apex++;
        const s32 ff = clampi(apex - j->ready[d] + 1, 1, 40);
        if (fabsf(j->fx[d][j->ready[d]]) > RF_SK(rf, 50.0F))   // (out by a ledge: a double jump back toward the centre first)
            j->dms[j->ndm++] = (RfAct){ MV_AIR, 24, (s8)cdir, M_NONE, 0, 0, 0, 0, 1, 0 };
        j->dms[j->ndm++] = (RfAct){ MV_AIR, (u8)(ff + 6), 1, M_NONE, 0, 0, 0, 0, 0, (u8)ff };
        if (j->fy[d][j->ready[d]] > 15.0F) {
            DM(MV_NONE, 0, 1);
            j->dms[j->ndm++] = (RfAct){ MV_AIR, 12, 1, M_NONE, 0, 0, 0, 0, 1, 0 };
            return;
        }
    }
    if ((j->kind == RFK_TRADE || j->kind == RFK_CLANK) && j->rface[d] != toward) {
        DM(MV_WALK, 3, 1), DM(MV_DASH, 4, 1), DM(MV_NONE, 0, 1);
    } else if (fabsf(j->rx[d]) > RF_SK(rf, 36.0F)) {
        DM(MV_DASH, 8, cdir), DM(MV_WAVEDASH, 0, cdir), DM(MV_NONE, 0, 1);
    } else if (D > 42.0F) {
        DM(MV_DASH, 8, 1), DM(MV_WALK, 10, 1), DM(MV_NONE, 0, 1);
    } else if (D < 8.0F) {
        DM(MV_WAVEDASH, 0, -1), DM(MV_DASH, 4, -1), DM(MV_NONE, 0, 1);
    } else {
        const u32 r = rnd(rf) % 4u;
        if (r == 0) DM(MV_WALK, 8, 1);
        else if (r == 1) DM(MV_WAVEDASH, 0, cdir);
        else if (r == 2) DM(MV_DASH, 5, -1);
        DM(MV_NONE, 0, 1);
        if (j->ndm < 3) DM(MV_WALK, 6, cdir);
    }
#undef DM
}

// an act that starts in the air (no waveland first, from the fighter's first ready tick): an aerial at once, or an air movement with no hop
static bool air_act(const RfAct *a) { return (a->mov == MV_NONE && a->move != M_NONE && a->move >= M_NAIR && a->mvar == 3) || (a->mov == MV_AIR && a->hop == 0); }
static s32 act_ready(const RfJob *j, s32 pt, const RfAct *a) { return air_act(a) ? j->ready[pt] : j->gready[pt]; }

// the attack and the defender's movement as a script from t0, the attacker's first input at `ja`
static void compose(RhythmFight *rf, const RfJob *j, const RfAct *a, s32 ja, const RfAct *dm, RfScript *s)
{
    memset(s, 0, sizeof *s);
    const s32 at = j->attacker, d = 1 - at;
    if (air_act(dm)) put_act(rf, s, d, dm, j->ready[d], dir_to(j, d), j->rface[d]);   // (the defender stays in the air: no waveland)
    else {
        put_pre(j, s, d);
        if (dm->mov != MV_NONE) put_act(rf, s, d, dm, j->gready[d], dir_to(j, d), j->rface[d]);
    }
    if (!air_act(a)) put_pre(j, s, at);
    put_act(rf, s, at, a, ja, dir_to(j, at), j->rface[at]);
}

// An air act against one defender movement. Its aerial is pressed so that its first active frame is the target (the press fixed), and the act's
// start is searched around the one its geometry was aimed with (a hop's height from the jump tables, the defender's flight there): each start
// gives the fighter a different place at the press; a contact a tick or two off is corrected by moving the press. Verified like fit_attack.
static bool fit_air(RhythmFight *rf, RfJob *j, const RfAct *a0, const RfAct *dm, s64 target, RfFit *out)
{
    static RfScript sc;
    RfRoll r;
    const s32 rel = (s32)(target - rf->base_tick), ready = act_ready(j, j->attacker, a0);
    const s32 su = air_startup(rf, j->attacker, a0->move), pre = a0->hop && a0->mvar ? a0->mvar : 0;
    if (su < 0) return false;
    const s32 press = rel - su;   // (the press's tick from t0)
    const s32 j0 = press - pre - a0->mlen;
    static const s8 offs[] = { 0, -3, 3, -6, 6 };
    bool any = false;
    for (size_t oi = 0; oi < sizeof offs; oi++) {
        RfAct a = *a0;
        const s32 jj = j0 + offs[oi], len = press - pre - jj;
        if (jj < ready || len < (a.hop ? (rf->jumpsquat[j->attacker] > 0 ? rf->jumpsquat[j->attacker] : 4) + 1 : 1) || len > 250 || (a.dj && a.dj >= len) || (a.ff && a.ff + 1 >= len)) continue;
        a.mlen = (u8)len;
        for (s32 fix = 0; fix < 2; fix++) {
            compose(rf, j, &a, jj, dm, &sc);
            roll(rf, &sc, rel + 2, j->attacker, -1, target, &r);
            const s64 got = FIRST(&r, EV_HIT_AD);
            if (!r.ok) return j->why[0]++, false;
            any |= got >= 0;
            if (got == target) {
                if (r.any < target) break;   // (another contact first)
                out->a = a, out->dm = *dm, out->j = jj, out->target = target;
                return true;
            }
            const s32 nl = (s32)a.mlen + (s32)(target - got);   // (a tick or two off: the press moved by that)
            if (got < 0 || fix || got > target + 3 || got < target - 3 || nl <= (a.dj > a.ff ? a.dj : a.ff) + 1 || nl > 250) break;
            a.mlen = (u8)nl;
        }
    }
    return j->why[any ? 4 : 2]++, false;
}

// one candidate against one defender movement: its contact from the attacker's ready tick, then the start that puts it on the target (verified)
static bool fit_attack(RhythmFight *rf, RfJob *j, const RfAct *a, const RfAct *dm, s64 target, RfFit *out)
{
    RfScript sc;
    RfRoll r;
    const s32 rel = (s32)(target - rf->base_tick);
    s32 jj = act_ready(j, j->attacker, a);
    if (a->mov == MV_AIR && a->move != M_NONE) return fit_air(rf, j, a, dm, target, out);
    for (s32 attempt = 0; attempt < 4; attempt++) {
        if (jj < 0 || jj > rel) return false;
        compose(rf, j, a, jj, dm, &sc);
        roll(rf, &sc, rel + 2, j->attacker, -1, target, &r);
        const s64 got = FIRST(&r, EV_HIT_AD);
        if (!r.ok) return j->why[0]++, false;
        if (got < 0) return j->why[attempt ? 1 : 2]++, false;
        if (got == target) {
            if (r.any < target) return j->why[3]++, false;   // (another contact first)
            out->a = *a, out->dm = *dm, out->j = jj, out->target = target;
            return true;
        }
        if (attempt == 0 && got > target) return j->why[2]++, false;   // (can't come sooner than from the ready tick)
        jj += (s32)(target - got);
    }
    return j->why[4]++, false;
}

// --- the defender's responses -----------------------------------------------------------------------------------------

// the tick (from a standing start at the base) port pt's normal first has an active hitbox; measured once per port and move at the match's start
static s32 measure_startup(RhythmFight *rf, s32 pt, s32 move)
{
    sim_load(rf->scratch, rf->base);
    const World *w = &rf->scratch->world;
    const s32 dir = px(rf, ft(w, 1 - pt)) >= px(rf, ft(w, pt)) ? 1 : -1;
    RfScript sc;
    memset(&sc, 0, sizeof sc);
    put_move(&sc, pt, 0, move, 0, dir, ft(w, pt)->posture.facing);
    for (s32 i = 0; i < 60; i++) {
        step_scratch(rf, &sc, i);
        if (hitbox_active(ft(w, pt))) return i;
    }
    return -1;
}
static void measure_dash(RhythmFight *rf, s32 pt)
{
    sim_load(rf->scratch, rf->base);
    const World *w = &rf->scratch->world;
    const s32 dir = px(rf, ft(w, 1 - pt)) >= px(rf, ft(w, pt)) ? 1 : -1;
    const f32 x0 = px(rf, ft(w, pt));
    RfScript sc;
    memset(&sc, 0, sizeof sc);
    for (s32 i = 0; i < RF_DASH_MAX; i++) sc.p[pt][i].sx = (s8)(dir * 127);
    sc.n = RF_DASH_MAX;
    for (s32 i = 0; i < RF_DASH_MAX; i++) {
        step_scratch(rf, &sc, i);
        rf->dashx[pt][i] = fabsf(px(rf, ft(w, pt)) - x0);
    }
}
// the jump tables: a full hop from a standstill toward the other fighter, the stick held forward ([1]: a double jump RF_DJ_AT ticks after leaving
// the ground); the fighter's offset from where it stood, k ticks after the jump press
static void measure_hop(RhythmFight *rf, s32 pt)
{
    for (s32 v = 0; v < 2; v++) {
        sim_load(rf->scratch, rf->base);
        const World *w = &rf->scratch->world;
        const s32 dir = px(rf, ft(w, 1 - pt)) >= px(rf, ft(w, pt)) ? 1 : -1;
        const f32 x0 = px(rf, ft(w, pt)), y0 = py(rf, ft(w, pt));
        static RfScript sc;
        memset(&sc, 0, sizeof sc);
        const RfAct c = { MV_AIR, RF_HOP_MAX - 1, 1, M_NONE, 0, 0, 0, 2, (u8)(v ? rf->jumpsquat[pt] + RF_DJ_AT : 0), 0 };
        put_air(rf, &sc, pt, 0, &c, dir);
        for (s32 i = 0; i < RF_HOP_MAX; i++) {
            step_scratch(rf, &sc, i);
            rf->hopx[pt][v][i] = (px(rf, ft(w, pt)) - x0) * (f32)dir, rf->hopy[pt][v][i] = py(rf, ft(w, pt)) - y0;
        }
    }
}

static s32 measure_jumpsquat(RhythmFight *rf, s32 pt)
{
    sim_load(rf->scratch, rf->base);
    const World *w = &rf->scratch->world;
    RfScript sc;
    memset(&sc, 0, sizeof sc);
    sc.p[pt][0].buttons = PAD_X;
    sc.n = 1;
    for (s32 i = 0; i < 20; i++) {
        step_scratch(rf, &sc, i);
        if (ft(w, pt)->situation != SM_GROUND) return i;
    }
    return 4;
}

static void plan_init(RhythmFight *rf, const RfJob *j, const RfFit *f, RfPlan *out)
{
    memset(out, 0, sizeof *out);
    out->t0 = rf->base_tick;
    out->beat = j->beat;
    out->contact = f->target;
    out->kind = j->kind;
    out->attacker = j->attacker;
    out->move_a = f->a.move;
    out->move_d = RF_NO_MOVE;
    out->mov_a = f->a.mov, out->mov_d = f->dm.mov;
    out->missed = j->missed;
    compose(rf, j, &f->a, f->j, &f->dm, &out->sc);
}

// the defender's pads from tick t on are cleared (its movement stops where its response starts)
static void clear_from(RfScript *s, s32 pt, s32 t)
{
    for (s32 i = t < 0 ? 0 : t; i < s->n; i++) memset(&s->p[pt][i], 0, sizeof(PadFrame));
}

// One response attempt `ri` for fitted attack `f` of the job's kind: true (and *out) when the contact is the kind's, on f's target
static bool try_response(RhythmFight *rf, RfJob *j, const RfFit *f0, s32 ri, RfPlan *out, bool *more)
{
    const s32 a = j->attacker, d = 1 - a;
    *more = false;
    RfFit f = *f0;
    const s32 rel = (s32)(f.target - rf->base_tick), rd = j->gready[d];
    RfRoll r;
    switch (j->kind) {
    case RFK_SHIELD: {   // the shield up a few ticks before the contact, held through it
        static const s32 lead[] = { 8, 5, 11, 3, 14 };
        if (ri >= (s32)(sizeof lead / sizeof lead[0])) return false;
        *more = ri + 1 < (s32)(sizeof lead / sizeof lead[0]);
        const s32 r0 = rel - lead[ri];
        if (r0 < rd) return false;
        for (s32 attempt = 0; attempt < 3; attempt++) {
            plan_init(rf, j, &f, out);
            RfScript *s = &out->sc;
            clear_from(s, d, r0 - 1);
            for (s32 t = r0; t <= rel; t++) OR(d, t, buttons, PAD_L);
            roll(rf, s, rel + 2, a, f.target, f.target + 1, &r);
            if (!r.ok || FIRST(&r, EV_HIT_AD) >= 0 || FIRST(&r, EV_SHIELD_AD) < 0) return false;
            const s64 got = FIRST(&r, EV_SHIELD_AD);
            if (got == f.target) return r.any == got;
            f.j += (s32)(f.target - got);   // (the bubble meets the hitbox earlier than the body would: start the attack that much later)
            if (f.j < act_ready(j, a, &f.a)) return false;
        }
        return false;
    }
    case RFK_SPOT: case RFK_ROLL: {   // the dodge pressed so its intangibility covers the contact the attack would have had
        static const s32 lead[] = { 5, 3, 7, 9, 11, 2 };
        if (ri >= (s32)(sizeof lead / sizeof lead[0])) return false;
        *more = ri + 1 < (s32)(sizeof lead / sizeof lead[0]);
        const s32 t0 = rel - lead[ri];
        const bool air = j->rair[d] && j->fy[d][clampi(rel, 0, RF_TRAJ - 1)] > 4.0F;   // (in the air there: an air dodge, its waveland dropped)
        if (t0 < (air ? j->ready[d] : rd) || (air && !rf->g->air_dodge)) return false;
        plan_init(rf, j, &f, out);
        RfScript *s = &out->sc;
        clear_from(s, d, air && j->ready[d] < t0 - 1 ? j->ready[d] : t0 - 1);
        // (a roll away from the attacker, unless that heads for the ledge from out here: then through, behind it)
        const f32 xd = j->rx[d];
        const s32 ddir = dir_to(j, d), rdir = (xd * (f32)-ddir > 0.0F && fabsf(xd) > RF_SK(rf, 25.0F)) ? ddir : -ddir;
        for (s32 t = t0; t < t0 + 2; t++) {
            OR(d, t, buttons, PAD_L);
            if (j->kind == RFK_SPOT) SET(d, t, sy, -127);
            else SET(d, t, sx, (s8)(rdir * 127));
        }
        roll(rf, s, rel + 2, a, f.target, f.target + 1, &r);
        return r.ok && r.any < 0 && r.d_intangible && r.a_active;
    }
    case RFK_TRADE: case RFK_CLANK: {   // the defender's own normal, started so its hitbox is out on the target
        // (an airborne defender answers with an aerial: neutral, forward, back, down or up air pressed where it is, its waveland dropped)
        const bool air = j->kind == RFK_TRADE && j->rair[d] && j->fy[d][clampi(rel, 0, RF_TRAJ - 1)] > 4.0F;
        static const u8 dm[] = { M_FTILT, M_JAB, M_DTILT, M_UTILT, M_FSMASH, M_DSMASH, M_USMASH };
        static const u8 am[] = { M_NAIR, M_FAIR, M_BAIR, M_DAIR, M_UAIR };
        static const s32 dd[] = { 0, -1, 1, -2, 2 };
        const s32 nm = air ? (s32)sizeof am : (s32)sizeof dm, nd = (s32)(sizeof dd / sizeof dd[0]);
        if (ri >= nm * nd) return false;
        *more = ri + 1 < nm * nd;
        if (j->kind == RFK_CLANK && !grounded_move(f.a.move)) return false;
        const s32 m2 = air ? am[ri / nd] : dm[ri / nd], delta = dd[ri % nd];
        const s32 su = air ? air_startup(rf, d, m2) : rf->startup[d][m2];
        if (su < 0) return false;
        for (s32 attempt = 0; attempt < 2; attempt++) {
            plan_init(rf, j, &f, out);
            RfScript *s = &out->sc;
            const s32 t0 = (s32)(f.target - rf->base_tick) - su + delta;
            if (t0 < (air ? j->ready[d] : rd)) return false;
            clear_from(s, d, air && j->ready[d] < t0 ? j->ready[d] : t0);
            const s32 ddir = dir_to(j, d);
            put_move(s, d, t0, m2, air ? 3 : 0, ddir, air ? j->rface[d] : ddir);
            out->move_d = (u8)m2;
            roll(rf, s, rel + 2, a, f.target, f.target + 1, &r);
            if (!r.ok) return false;
            if (j->kind == RFK_TRADE) return FIRST(&r, EV_HIT_AD) == f.target && FIRST(&r, EV_HIT_DA) == f.target && FIRST(&r, EV_CLANK) < 0 && r.any == f.target;
            const s64 cl = FIRST(&r, EV_CLANK);
            if (cl < 0) return false;
            if (cl == f.target && r.any == cl) return true;
            f.j += (s32)(f.target - cl);   // (the clank came early or late: shift the attack by that and look again)
            if (f.j < act_ready(j, a, &f.a)) return false;
        }
        return false;
    }
    default: plan_init(rf, j, &f, out); return true;
    }
}

// --- the plan's end: the next base -----------------------------------------------------------------------------------------

// the lookahead's sound events: the game's sounds the plan's contact starts (RfGameOps.sfx: Melee's MELEE_EV_SFX, SSB64's SSB64_EV_SFX)
// (a voice line or a footstep isn't a hit sound: RF_SFX_F_VOICE | RF_SFX_F_STEP)
typedef struct RfSink {
    const RfGameOps *g;
    RfPlan *p;
} RfSink;
static void sfx_sink(void *user, const SimEvent *ev)
{
    const RfSink *k = user;
    RfPlan *p = k->p;
    const s64 dt = (s64)ev->tick - p->contact;
    u32 id, fl;
    if (dt < -RF_BLOB_FAR || dt > RF_BLOB_POST || (s64)ev->tick < p->t0 || !k->g->sfx(ev->kind, ev->args, ev->nargs, &id, &fl)) return;
    if (fl & (RF_SFX_F_VOICE | RF_SFX_F_STEP)) return;
    if (p->nw == 32) memmove(p->wsfx, p->wsfx + 1, 31 * sizeof *p->wsfx), memmove(p->wdt, p->wdt + 1, 31), p->nw = 31;   // (full: the farthest goes, the first: tick order)
    p->wsfx[p->nw] = id, p->wdt[p->nw++] = (s8)dt;
    if (dt == 0 && p->nsfx < 8) p->sfx[p->nsfx++] = id;
}

// The contact's hit sound: of its sounds, the loudest with a known lead (rhythmfight_set_sound), else the first.
static u32 rf_hit_sound(const RhythmFight *rf, const RfPlan *p)
{
    f32 amp = -1.0F;
    u32 id = p->nsfx ? p->sfx[0] : 0;
    for (s32 i = 0; i < p->nsfx; i++)
        for (u32 k = 0; k < rf->nsnd; k++)
            if (rf->snd[k].id == p->sfx[i] && rf->snd[k].amp > amp) amp = rf->snd[k].amp, id = p->sfx[i];
    return id;
}

// The contact's BLOB sound (research/ui/rhythm_fight.md §13): its hit sound (above; not a dodge's), else, a dodge or a contact the lookahead heard
// nothing at, the loudest known sound started near it (RF_BLOB_PRE before to RF_BLOB_POST after: the attack's swing, the dodge's own; the nearest
// among equals), else the nearest one started before that (a shielded attack's swing, from its startup). One started up to the contact is taken
// before any after it: the plan's script ends at the contact and its rollout plays neutral input after, but the live match plays the next
// exchange's, and a game whose sound scripts run after the status's main (Smash 4: claim sm4sh.audio.script-after-main) drops a sound the
// rollout heard when that input changes the motion (Fox's forward air landing on its frame 4: its swing and voice never played, app_chartfight).
// Its tick in *tick, and in *slot its place among the sounds (no voice line or step) started on that tick. 0: none at all.
static u32 rf_blob_sound(const RhythmFight *rf, const RfPlan *p, s64 *tick, u8 *slot)
{
    const bool dodge = p->kind == RFK_SPOT || p->kind == RFK_ROLL;
    *tick = p->contact, *slot = 0;
    if (!dodge && p->nsfx) {
        const u32 id = rf_hit_sound(rf, p);
        for (s32 i = 0; i < p->nsfx; i++)
            if (p->sfx[i] == id) {
                *slot = (u8)i;
                break;
            }
        return id;
    }
    s32 pick = -1;
    f32 amp = -2.0F;
    s32 near = 1 << 20;
    bool by_contact = false;   // (one started up to the contact found: the later ones are not candidates)
    for (s32 i = 0; i < p->nw; i++)
        by_contact |= p->wdt[i] <= 0 && p->wdt[i] >= -RF_BLOB_PRE;
    for (s32 i = 0; i < p->nw; i++) {
        if (by_contact && p->wdt[i] > 0) continue;
        const bool far = p->wdt[i] < -RF_BLOB_PRE;
        f32 a = -1.0F;   // (not measured yet: below every measured sound)
        for (u32 k = 0; k < rf->nsnd && !far; k++)
            if (rf->snd[k].id == p->wsfx[i]) a = rf->snd[k].amp;
        if (far) a = -1.5F;   // (a far one only when none is near)
        const s32 d = p->wdt[i] < 0 ? -p->wdt[i] : p->wdt[i];
        if (a > amp || (a == amp && d < near)) amp = a, near = d, pick = i;
    }
    if (pick < 0) return 0;
    *tick = p->contact + p->wdt[pick];
    for (s32 i = 0; i < pick; i++) *slot += p->wdt[i] == p->wdt[pick];
    return p->wsfx[pick];
}

// does the script's contact of `kind` land on `target`, with no contact before it? (the same tests the search used)
static bool kind_ok(const RfRoll *r, s32 kind, s64 target)
{
    if (!r->ok) return false;
    switch (kind) {
    case RFK_TRADE: return FIRST(r, EV_HIT_AD) == target && FIRST(r, EV_HIT_DA) == target && r->any == target;
    case RFK_CLANK: return FIRST(r, EV_CLANK) == target && r->any == target;
    case RFK_SHIELD: return FIRST(r, EV_SHIELD_AD) == target && FIRST(r, EV_HIT_AD) < 0 && r->any == target;
    case RFK_SPOT: case RFK_ROLL: return (r->any < 0 || r->any > target) && r->d_intangible && r->a_active;
    default: return FIRST(r, EV_HIT_AD) == target && r->any == target;
    }
}

// The plan played from the base to its contact (its script ends there), then RF_TAIL neutral ticks: the contact is the kind's on its tick, nobody
// leaves the stage, the state on the tick after the contact is saved (the next base, into nbase), the sounds of the contact recorded, the
// distances measured. False: the plan doesn't hold.
static bool finish(RhythmFight *rf, RfPlan *p)
{
    const s32 n = (s32)(p->contact - rf->base_tick) + 1;
    if (n < 1 || n > RF_SCRIPT_MAX - 1) return false;
    p->sc.n = n;
    const SimEventSink sink0 = rf->scratch->events;
    p->nsfx = p->nw = 0;
    p->bad_contact = false;
    RfSink sk = { rf->g, p };
    rf->scratch->events = (SimEventSink){ sfx_sink, &sk };
    const s32 tail = (s32)rf->span + 4 > RF_TAIL ? (s32)rf->span + 4 : RF_TAIL;
    // (from a checkpoint up to the sound window: every tick whose sounds the plan keeps, and the contact's, stepped here)
    s32 rec = -1, from = 0;
    const s32 i0 = ck_begin(rf, &p->sc, n + tail < RF_SCRIPT_MAX ? n + tail : RF_SCRIPT_MAX, n - RF_BLOB_FAR - 3, &rec, &from);
    RfCkRec *ckr = rec >= 0 ? &rf->ck->rec[rec] : NULL;
    rf->st.rollouts++;
    const World *w = &rf->scratch->world;
    const s32 a = p->attacker, d = 1 - a;
    const f32 xa0 = rf->ck && rf->ck->bgen == rf->base_gen ? rf->ck->bx[a] : px(rf, ft(w, a)), xd0 = rf->ck && rf->ck->bgen == rf->base_gen ? rf->ck->bx[d] : px(rf, ft(w, d));
    p->gap0 = fabsf(xa0 - xd0);
    RfRoll r;
    for (s32 k = 0; k < 5; k++) r.first[k] = -1;
    r.any = -1, r.ok = true, r.d_intangible = r.a_active = false;
    bool ok = true;
    s32 land[2] = { -1, -1 };   // the first tick after the contact each can act on the ground (left alone)
    p->launch = p->air = false;
    p->aerial = aerial_move(p->move_a) || (p->move_d != RF_NO_MOVE && aerial_move(p->move_d));
    const f32 edge_a = fmaxf(RF_SK(rf, RF_EDGE_TAIL), fabsf(xa0) + 3.0F), edge_d = fmaxf(RF_SK(rf, p->blow ? RF_BLOW_EDGE : RF_EDGE_TAIL), fabsf(xd0) + 3.0F);
    for (s32 i = 0; i < i0 && ok; i++) {   // (the ticks the checkpoint skipped, as the earlier rollout saw them: i < n, before the contact)
        const u16 o = ckr->obs[i];
        const u32 f = ck_scan(o, a);
        for (u32 b = 1; b <= EV_SHIELD_DA; b <<= 1)
            if ((f & b) && r.first[ev_bit_index(b)] < 0) r.first[ev_bit_index(b)] = rf->base_tick + i;
        if (f && r.any < 0) r.any = rf->base_tick + i;
        const bool low_a = o & (a ? CKO_LOW1 : CKO_LOW0), low_d = o & (d ? CKO_LOW1 : CKO_LOW0);
        if (!(o & CKO_LIVE0) || !(o & CKO_LIVE1) || low_a || fabsf(ckr->x[a][i]) > edge_a || low_d || fabsf(ckr->x[d][i]) > edge_d) ok = false;
    }
    for (s32 i = i0; i < n + tail && ok; i++) {
        const s64 t = rf->base_tick + i;
        step_scratch(rf, &p->sc, i);
        ck_obs(rf, w, ckr, i);
        if (ckr && i + 1 < n - RF_BLOB_FAR - 3 && ((i + 1) % RF_CK_STRIDE == 0 || (i + 1 == from && from > i0 + RF_CK_MIN))) ck_save(rf, rec, i + 1);
        if (i < n) {
            const u32 f = scan(w, a, d);
            for (u32 b = 1; b <= EV_SHIELD_DA; b <<= 1)
                if ((f & b) && r.first[ev_bit_index(b)] < 0) r.first[ev_bit_index(b)] = t;
            if (f && r.any < 0) r.any = t;
        }
        if (t == p->contact) {
            r.d_intangible = intangible(rf, ft(w, d));
            r.a_active = hitbox_active(ft(w, a));
            p->travel_a = fabsf(px(rf, ft(w, a)) - xa0), p->travel_d = fabsf(px(rf, ft(w, d)) - xd0);
            p->air = ft(w, a)->situation != SM_GROUND || ft(w, d)->situation != SM_GROUND;
            if (!p->idle && !kind_ok(&r, p->fallback ? RFK_HIT : p->kind, p->contact)) ok = false, p->bad_contact = true;
            else sim_save(rf->scratch, rf->nbase);
        }
        if (p->blow_ko && i >= n) {   // (a KO blow: the loser may fly off and die; the winner stays on)
            if (!ft_alive(rf, w, a) || ft_off(rf, w, a, fmaxf(RF_SK(rf, RF_EDGE_TAIL), fabsf(xa0) + 3.0F))) ok = false;
        } else if (!ft_alive(rf, w, 0) || !ft_alive(rf, w, 1) || ft_off(rf, w, a, fmaxf(RF_SK(rf, RF_EDGE_TAIL), fabsf(xa0) + 3.0F)) ||
                   ft_off(rf, w, d, fmaxf(RF_SK(rf, p->blow ? RF_BLOW_EDGE : RF_EDGE_TAIL), fabsf(xd0) + 3.0F)))
            ok = false;
        if (i >= n)
            for (s32 pt = 0; pt < 2; pt++) {
                const Entity *e = ft(w, pt);
                if (land[pt] < 0 && e->situation == SM_GROUND && ft_can_act(rf, w, pt)) land[pt] = i - n + 1;
                // a launch: tumble (the game's: Melee's DamageFly, knockback past its threshold) or still well off the ground 20 ticks on, left alone
                if ((i - n < 4 && rf->g->is_tumble(e)) || (i - n == 20 && e->situation != SM_GROUND && py(rf, e) > 15.0F))
                    p->launch = true;
            }
    }
    rf->scratch->events = sink0;
    if (ok && p->blow_ko) {   // (a KO blow holds only when the loser is KO'd in the tail)
        ok = !ft_alive(rf, w, d);
        p->after = 0.0F, p->good = true;
    } else if (ok) {
        const Entity *ea = ft(w, a), *ed = ft(w, d);
        const f32 xm = fmaxf(fabsf(px(rf, ea)), fabsf(px(rf, ed))), dist = fabsf(px(rf, ea) - px(rf, ed));
        p->after = -fmaxf(0.0F, xm - RF_SK(rf, 35.0F)) * 0.06F - fmaxf(0.0F, dist - 30.0F) * 0.05F - fmaxf(0.0F, py(rf, ea)) * 0.04F - fmaxf(0.0F, py(rf, ed)) * 0.04F -
                   (ea->situation != SM_GROUND ? 0.5F : 0.0F) - (ed->situation != SM_GROUND ? 0.5F : 0.0F);
        const s32 lm = land[0] < 0 || land[1] < 0 ? tail : land[0] > land[1] ? land[0] : land[1];
        p->after -= fmaxf(0.0F, (f32)lm - 0.6F * (f32)rf->span) * 0.08F;   // (both back on their feet soon enough to make the next beat)
        if (p->aerial) p->after += rf->cfg.aerial_bias;   // (the mode wants fighting in the air: an aerial exchange is preferred)
        p->good = (f32)lm <= 0.75F * (f32)rf->span && xm < RF_SK(rf, 55.0F);
    }
    if (!ok && p->idle) {   // (an idle plan always holds: its end is saved whatever the tail does)
        sim_load(rf->scratch, rf->base);
        for (s32 i = 0; i < n; i++) step_scratch(rf, &p->sc, i);
        sim_save(rf->scratch, rf->nbase);
        return true;
    }
    return ok;
}

// --- filler: neutral play where the fighters used to stand (research/ui/rhythm_fight.md §14) ------------------------------------
//
// A rest, the time after the last target and the "both stand" fallback become short SEGMENTS of neutral play: walks and dashes that keep
// the pair at a fighting distance near the middle, dash dances, short hops (an aerial whiffed at the top when the other is far), full hops,
// crouches, shields, turns and whiffed jabs and tilts at range. A segment is rolled out from its base like any plan: it is kept only when
// nobody touches anybody (no hit, shield hit or clank: an off-beat contact would muddle the rhythm) and both end on the ground able to act,
// near each other and the middle, so the next exchange plans from a state like a standing one. Variants are drawn from the filler's own
// random numbers (rf->frng), so the exchanges' own draws are the same with filler on or off. An exchange's wait (its attacker free with no
// input before its approach, the defender before its response) gets the same kind of filler written into the plan, kept only when the plan
// still holds (its contact of its kind on its tick, nothing before it): the tick the exchange was planned for is never given up for filler.

enum { FA_STAND, FA_WALK, FA_DASH, FA_DANCE, FA_HOP, FA_JUMP, FA_CROUCH, FA_SHIELD, FA_WHIFF, FA_WAVEDASH, FA_TURN, FA_COUNT };
#define FA_ALL ((1u << FA_COUNT) - 1u)
// in an exchange's wait the fighter stays where it stands (its approach was fitted from there): hops in place, crouches, shields, turns, a
// whiff at range (the attacker); the defender (hit where it stands) no attack
#define FA_WAIT_A ((1u << FA_STAND) | (1u << FA_HOP) | (1u << FA_CROUCH) | (1u << FA_SHIELD) | (1u << FA_WHIFF) | (1u << FA_TURN))
#define FA_WAIT_D ((1u << FA_STAND) | (1u << FA_HOP) | (1u << FA_CROUCH) | (1u << FA_SHIELD) | (1u << FA_TURN))

static u32 frnd(RhythmFight *rf)
{
    rf->frng = rf->frng * 1664525u + 1013904223u;
    return rf->frng >> 8;
}
static s32 frange(RhythmFight *rf, s32 lo, s32 hi) { return lo + (s32)(frnd(rf) % (u32)(hi - lo + 1)); }

// One action of port pt's filler from tick t (the action's inputs end before t1). x, xo: its x and the other's; face: its facing. Returns the
// tick it should be back to neutral by (its inputs, then the time its action takes to settle), or t when nothing fits.
// `quiet`: the actions that make a sound (a hop, a jump, a shield, a whiff, a wavedash) are over by then (the contact's blob is picked from the
// sounds before it), the others (a stand, a walk, a dash, a crouch, a turn) by t1.
static s32 fill_action(RhythmFight *rf, RfScript *s, s32 pt, s32 t, s32 t1, s32 quiet, f32 x, f32 xo, s32 face, u32 allow)
{
    const s32 js = rf->jumpsquat[pt] > 0 ? rf->jumpsquat[pt] : 4, rem = t1 - t, qrem = (quiet < t1 ? quiet : t1) - t;
    const f32 D = fabsf(xo - x);
    const s32 toward = xo >= x ? 1 : -1, centre = x > 0.0F ? -1 : 1;
    // spacing first: far from the middle, too far from the other or on top of it
    s32 want = 0, wdir = 0;
    if (fabsf(x) > RF_SK(rf, 40.0F)) want = 1, wdir = centre;
    else if (D > 40.0F) want = 1, wdir = toward;
    else if (D < 12.0F && fabsf(x) < RF_SK(rf, 40.0F)) want = 1, wdir = -toward;
    if (want && (allow & ((1u << FA_WALK) | (1u << FA_DASH))) && rem >= 8) {
        if ((allow & (1u << FA_DASH)) && (frnd(rf) & 1)) return put_movement(rf, s, pt, t, MV_DASH, frange(rf, 5, rem < 12 ? 5 : 10), wdir) + 6;
        if (allow & (1u << FA_WALK)) return put_movement(rf, s, pt, t, MV_WALK, frange(rf, 6, rem < 16 ? 6 : 14), wdir) + 4;
    }
    for (s32 tries = 0; tries < 8; tries++) {
        const s32 a = (s32)(frnd(rf) % FA_COUNT);
        if (!(allow & (1u << a))) continue;
        const s32 dir = frnd(rf) & 1 ? toward : -toward;
        switch (a) {
        case FA_STAND: return t + frange(rf, 3, rem < 10 ? 3 : 10);
        case FA_WALK:
            if (rem < 10) break;
            return put_movement(rf, s, pt, t, MV_WALK, frange(rf, 5, rem < 16 ? 5 : 12), D > 30.0F ? toward : D < 18.0F ? -toward : dir) + 4;
        case FA_DASH:
            if (rem < 12) break;
            return put_movement(rf, s, pt, t, MV_DASH, frange(rf, 4, rem < 18 ? 4 : 9), D > 30.0F ? toward : D < 18.0F ? -toward : dir) + 8;
        case FA_DANCE: {   // a dash one way and straight back
            if (rem < 16) break;
            const s32 k = frange(rf, 3, 5);
            s32 e = put_movement(rf, s, pt, t, MV_DASH, k, dir);
            e = put_movement(rf, s, pt, e, MV_DASH, k, -dir);
            return e + 8;
        }
        case FA_HOP: {   // a short hop, in place or drifting; at range an aerial at its top (it can't reach)
            if (qrem < js + 30) break;
            OR(pt, t, buttons, PAD_X);
            const s32 drift = (allow & (1u << FA_DASH)) ? (s32)(frnd(rf) % 3u) - 1 : 0;   // (in an exchange's wait: in place)
            if (drift)
                for (s32 i = js; i < js + 14; i++) SET(pt, t + i, sx, (s8)(drift * toward * 70));
            if ((allow & (1u << FA_WHIFF)) && D > 34.0F && (frnd(rf) & 1)) OR(pt, t + js + 5, buttons, PAD_A);
            return t + js + 30;
        }
        case FA_JUMP: {   // a full hop, drifting a little
            if (qrem < js + 46) break;
            for (s32 i = 0; i <= js + 1; i++) OR(pt, t + i, buttons, PAD_X);
            const s32 drift = D > 30.0F ? toward : D < 16.0F ? -toward : 0;
            if (drift)
                for (s32 i = js; i < js + 16; i++) SET(pt, t + i, sx, (s8)(drift * 60));
            return t + js + 46;
        }
        case FA_CROUCH: {
            if (rem < 12) break;
            const s32 k = frange(rf, 6, rem < 20 ? 6 : 14);
            for (s32 i = 0; i < k; i++) SET(pt, t + i, sy, -70);
            return t + k + 6;
        }
        case FA_SHIELD: {   // up, held a moment, dropped (the shield's release runs out by itself)
            if (qrem < 26) break;
            const s32 k = frange(rf, 5, 10);
            for (s32 i = 0; i < k; i++) OR(pt, t + i, buttons, PAD_L);
            return t + k + 18;
        }
        case FA_WHIFF: {   // a jab or a tilt at the other from too far to reach (a turn first when it faces away)
            if (D < 30.0F || qrem < 46) break;
            s32 e = t;
            if (face != toward) {
                for (s32 i = 0; i < 2; i++) SET(pt, e + i, sx, (s8)(toward * 45));
                e += 12;
            }
            static const u8 mv[] = { M_JAB, M_FTILT, M_DTILT, M_UTILT };
            e = put_move(s, pt, e, mv[frnd(rf) % 4u], 0, toward, toward);
            return e + 26;
        }
        case FA_WAVEDASH:
            if (qrem < js + 16) break;
            return put_movement(rf, s, pt, t, MV_WAVEDASH, 0, D > 30.0F ? toward : D < 18.0F ? -toward : dir) + 14;
        case FA_TURN: {   // a turn round and back (a look over the shoulder), or once toward the other when it faces away
            if (rem < 28) break;
            if (face != toward) {
                for (s32 i = 0; i < 2; i++) SET(pt, t + i, sx, (s8)(toward * 45));
                return t + 14;
            }
            for (s32 i = 0; i < 2; i++) SET(pt, t + i, sx, (s8)(-toward * 45));
            for (s32 i = 0; i < 2; i++) SET(pt, t + 13 + i, sx, (s8)(toward * 45));
            return t + 27;
        }
        default: break;
        }
    }
    return t;
}

// Port pt's filler from t0 to t1 (script ticks): actions with short pauses between them until none fits.
static void fill_port(RhythmFight *rf, RfScript *s, s32 pt, s32 t0, s32 t1, f32 x, f32 xo, s32 face, u32 allow, s32 quiet)
{
    s32 t = t0 + frange(rf, 0, 3);
    for (s32 k = 0; k < 6 && t1 - t >= 6; k++) {
        const s32 e = fill_action(rf, s, pt, t, t1, quiet, x, xo, face, allow);
        if (e <= t) break;
        if (e > t1) {   // (an action that runs past the window: its inputs cleared back to where it began)
            for (s32 i = t; i < s->n && i < RF_SCRIPT_MAX; i++) memset(&s->p[pt][i], 0, sizeof(PadFrame));
            break;
        }
        t = e + frange(rf, 0, 3);
    }
}

// A filler segment's script rolled out from the base: nobody touches anybody, nobody leaves the stage, and at its end (the tick after its last)
// both stand on the ground able to act, near the middle and each other. That end is saved (rf->nbase). True: it holds.
// "Near": within 55 of the middle and of each other, or at least 4 closer than at the start (a segment brings a stray fighter back).
static bool fill_check(RhythmFight *rf, const RfScript *sc, s32 n)
{
    sim_load(rf->scratch, rf->base);
    rf->st.rollouts++;
    const World *w = &rf->scratch->world;
    const f32 x0[2] = { fabsf(px(rf, ft(w, 0))), fabsf(px(rf, ft(w, 1))) }, d0 = fabsf(px(rf, ft(w, 0)) - px(rf, ft(w, 1)));
    for (s32 i = 0; i < n; i++) {
        step_scratch(rf, sc, i);
        if (scan(w, 0, 1) || !ft_alive(rf, w, 0) || !ft_alive(rf, w, 1) || ft_off(rf, w, 0, RF_SK(rf, RF_LOST_X + 4.0F)) || ft_off(rf, w, 1, RF_SK(rf, RF_LOST_X + 4.0F))) return false;
    }
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = ft(w, pt);
        if (e->situation != SM_GROUND || !ft_can_act(rf, w, pt) || fabsf(px(rf, e)) > fmaxf(RF_SK(rf, 55.0F), x0[pt] - 4.0F)) return false;
    }
    if (fabsf(px(rf, ft(w, 0)) - px(rf, ft(w, 1))) > fmaxf(55.0F, d0 - 4.0F)) return false;
    sim_save(rf->scratch, rf->nbase);
    return true;
}

// p (a rest's or an idle plan's: both neutral from t0 to its "contact", the segment's last tick) given filler for both fighters. False: no
// variant held; p is left neutral and its end is as finish() saves it.
static bool fill_segment(RhythmFight *rf, RfPlan *p)
{
    const s32 n = (s32)(p->contact - rf->base_tick) + 1;
    if (!rf->filler || n < 12 || n > RF_SCRIPT_MAX - 1) return false;
    // each fighter's filler starts once it stands on the ground able to act (left alone from the base: a launched one lands first)
    sim_load(rf->scratch, rf->base);
    const World *w = &rf->scratch->world;
    f32 x[2] = { 0.0F, 0.0F };
    s32 face[2] = { 1, 1 }, from[2] = { -1, -1 };
    for (s32 i = 0; i < n - 12 && (from[0] < 0 || from[1] < 0); i++) {
        for (s32 pt = 0; pt < 2; pt++)
            if (from[pt] < 0 && ft(w, pt)->situation == SM_GROUND && ft_can_act(rf, w, pt)) from[pt] = i, face[pt] = ft(w, pt)->posture.facing >= 0 ? 1 : -1;
        if (from[0] >= 0 && from[1] >= 0) break;
        step_scratch(rf, NULL, 0);
    }
    if (from[0] < 0 || from[1] < 0 || !ft_alive(rf, w, 0) || !ft_alive(rf, w, 1)) return false;
    for (s32 pt = 0; pt < 2; pt++) x[pt] = px(rf, ft(w, pt));   // (where they are once both can act: close enough for the choices)
    static RfScript sc;
    for (s32 k = 0; k < RF_FILL_TRIES; k++) {
        memset(&sc, 0, sizeof sc);
        if (k < RF_FILL_TRIES - 1)
            for (s32 pt = 0; pt < 2; pt++) fill_port(rf, &sc, pt, from[pt], n - 4, x[pt], x[1 - pt], face[pt], FA_ALL, n);
        else   // (the last try: a fighter out by an edge walks back toward the middle, the other stands)
            for (s32 pt = 0; pt < 2; pt++)
                if (fabsf(x[pt]) > RF_SK(rf, 35.0F) && n - 8 - from[pt] >= 6) put_movement(rf, &sc, pt, from[pt], MV_WALK, n - 8 - from[pt] < 20 ? n - 8 - from[pt] : 20, x[pt] > 0.0F ? -1 : 1);
        sc.n = n;
        if (fill_check(rf, &sc, n)) {
            p->sc = sc;
            p->fill = true;
            return true;
        }
    }
    return false;
}

// Port pt's inputs from script tick `from` on moved by dl ticks (later when > 0; the ones pushed past n dropped, the gap left neutral).
static void shift_port(RfScript *s, s32 pt, s32 from, s32 dl, s32 n)
{
    static PadFrame tmp[RF_SCRIPT_MAX];
    for (s32 i = 0; i < n; i++) tmp[i] = s->p[pt][i];
    for (s32 i = from; i < n; i++) memset(&s->p[pt][i], 0, sizeof(PadFrame));
    for (s32 i = from; i < n; i++)
        if (i + dl >= from + (dl < 0 ? dl : 0) && i + dl < n && i + dl >= 0) s->p[pt][i + dl] = tmp[i];
}

// The exchange's waits get filler: for each fighter (the attacker first), its longest run of ticks free on the ground with no planned input,
// filled up to RF_DECO_TAIL before its next input (and RF_DECO_QUIET before the contact), kept when the plan still holds (finish: its contact
// of its kind on its tick, nothing before it, nobody off the stage; its end saved again). The plan as it was when no variant holds.
static void decorate(RhythmFight *rf, RfPlan *p)
{
    if (!rf->filler || p->idle) return;
    const s32 n = (s32)(p->contact - rf->base_tick) + 1;
    if (n < RF_DECO_MIN + RF_DECO_TAIL || n > RF_SCRIPT_MAX - 1) return;
    // each port's free ticks with no input (a rollout of the plan as it is)
    static u8 freeq[2][RF_SCRIPT_MAX];
    sim_load(rf->scratch, rf->base);
    rf->st.rollouts++;
    const World *w = &rf->scratch->world;
    f32 x0[2], face0[2];
    for (s32 pt = 0; pt < 2; pt++) x0[pt] = px(rf, ft(w, pt)), face0[pt] = ft(w, pt)->posture.facing;
    for (s32 i = 0; i < n; i++) {
        for (s32 pt = 0; pt < 2; pt++) {
            const PadFrame *f = &p->sc.p[pt][i];
            const bool none = !f->buttons && !f->sx && !f->sy && !f->cx && !f->cy && !f->l && !f->r;
            freeq[pt][i] = none && ft_free(rf, w, pt);
        }
        step_scratch(rf, &p->sc, i);
    }
    bool changed = false;
    const s32 order[2] = { p->attacker, 1 - p->attacker };
    static RfPlan q;
    for (s32 oi = 0; oi < 2; oi++) {
        const s32 pt = order[oi];
        s32 best0 = -1, best1 = -1;   // the longest run [best0, best1) of free, input-less ticks
        for (s32 i = 0; i < n;) {
            if (!freeq[pt][i]) {
                i++;
                continue;
            }
            s32 e = i;
            while (e < n && freeq[pt][e]) e++;
            if (e - i > best1 - best0) best0 = i, best1 = e;
            i = e;
        }
        if (best0 < 0) continue;
        const s32 end = best1 - RF_DECO_TAIL;
        if (end - best0 < RF_DECO_MIN) continue;
        // where it stands then (its place at the window's start, as the rollout had it: the plan's start place is close enough for the choice)
        for (s32 k = 0; k < RF_DECO_TRIES; k++) {
            q = *p;
            for (s32 i = best0; i < end; i++) memset(&q.sc.p[pt][i], 0, sizeof(PadFrame));
            fill_port(rf, &q.sc, pt, best0, end, x0[pt], x0[1 - pt], face0[pt] >= 0 ? 1 : -1, pt == p->attacker ? FA_WAIT_A : FA_WAIT_D, n - 1 - RF_DECO_QUIET);
            q.sc.n = n;
            bool fok = finish(rf, &q);
            // (the attacker's approach a tick or two off after its filler: its inputs after the window shifted by the difference, as fit_attack does)
            for (s32 fix = 0; !fok && fix < 2 && pt == p->attacker; fix++) {
                RfRoll r;
                roll(rf, &q.sc, n + 2, p->attacker, p->contact, p->contact + 1, &r);
                if (!r.ok || r.any < 0) break;
                const s32 dl = (s32)(p->contact - r.any);
                if (!dl || dl > 6 || dl < -6 || best1 + dl < end + 2) break;
                shift_port(&q.sc, pt, best1, dl, n);
                fok = finish(rf, &q);
            }
            if (fok) {
                *p = q;
                changed = true;
                break;
            }
        }
    }
    if (changed) rf->st.deco_ok++;
    else rf->st.deco_plain++;
    finish(rf, p);   // (its end saved again: a refused variant overwrote it)
}

static bool align(RhythmFight *rf, RfJob *j, const RfFit *f, s32 ri, RfPlan *p);

// --- critical blows (research/ui/rhythm_fight.md §15) ---------------------------------------------------------------------------

static s32 blow_at(const RhythmFight *rf, s64 tick)
{
    for (u32 i = 0; i < rf->nbl; i++)
        if ((s64)rf->bl[i].B == tick) return (s32)i;
    return -1;
}

// the loser's percent levels tried, strongest first: a KO blow's send it past the blast line from the middle; the others' are the strongest
// whose flight the tail check keeps on the stage (the smashes at the mode's 0.7 knockback)
// (a KO blow that finds no KO falls back to the on-stage levels: a strong hit rather than none)
static const f32 kBlowPct[] = { 300.0F, 240.0F, 190.0F, 150.0F, 90.0F, 65.0F, 45.0F, 25.0F, 10.0F };
#define RF_BLOW_KO_LEVELS 4
#define RF_BLOW_LEVELS 9

static void set_pct(World *w, s32 port, f32 pct)
{
    Entity *e = (Entity *)ft(w, port);
    if (e) e->fighter.percent = pct;
}

// --- the job: the next exchange's plan, from the base --------------------------------------------------------------------

// A blow's winner as the plan starting at the base knows it: the mode decides it at the finalize tick F, and a plan knows it when it starts
// RF_BLOW_PLAN ticks or more after F (less when the blow is closer to F than RF_BLOW_NEED + RF_BLOW_PLAN: then from F + what's left; F at
// the least), so the planner, running ahead of the match, plans it while the match plays those ticks. The rule is a function of the base's
// tick, not of how far ahead of the match the planner is: the plans are the same however fast it runs. Returns the winner (0, 1; -1 a tie),
// -2 not known to this plan, -3 known to it but not given yet (the planner waits for rhythmfight_blow_winner).
static s32 blow_known(const RhythmFight *rf, s32 k)
{
    const s64 F = rf->bl[k].F, room = (s64)rf->bl[k].B - F - RF_BLOW_NEED;
    const s64 lag = room < 0 ? 0 : room < RF_BLOW_PLAN ? room : RF_BLOW_PLAN;
    if (rf->base_tick < F + lag) return -2;
    return rf->bl[k].winner == -2 ? -3 : rf->bl[k].winner;
}

static void job_setup(RhythmFight *rf)
{
    RfJob *j = &rf->job;
    j->phase = 0;
    j->nfit = j->oi = j->ri = 0;
    j->fb_mode = false;
    j->have_best = false, j->nacc = 0;
    j->fits_want = RF_FITS_WANT, j->try_fits = RF_TRY_FITS;
    memset(j->why, 0, sizeof j->why);
    j->target = j->beat;
    if (rf->cfg.list) {   // the aftermath plans for the next target: the gap from this one to it (the last one: a default)
        const s64 nx = rf_beat_tick(rf, beat_index_of(rf, j->beat) + 1);
        const f64 g = nx >= RF_FAR ? RF_SPAN_DEFAULT : (f64)(nx - j->beat);
        rf->span = g < 12.0 ? 12.0 : g > 60.0 ? 60.0 : g;
        if (j->blow >= 0) rf->span = rf->bl[j->blow].ko ? 110.0 : 60.0;   // (a blow: the loser's whole flight checked, to the blast line for a KO)
    }
    build_cands(rf, j);
    build_dms(rf, j);
}

static void chain_save(const RhythmFight *rf, RfChain *c)
{
    c->rng = rf->rng, c->frng = rf->frng;
    memcpy(c->kind_bag, rf->kind_bag, sizeof c->kind_bag);
    c->nbag = rf->nbag, c->bag_i = rf->bag_i;
    c->next_attacker = rf->next_attacker;
    memcpy(c->recent, rf->recent, sizeof c->recent);
    c->last_beat_idx = rf->last_beat_idx, c->rest_beat = rf->rest_beat;
    c->idle_beats = rf->idle_beats;
}
static void chain_load(RhythmFight *rf, const RfChain *c)
{
    rf->rng = c->rng, rf->frng = c->frng;
    memcpy(rf->kind_bag, c->kind_bag, sizeof c->kind_bag);
    rf->nbag = c->nbag, rf->bag_i = c->bag_i;
    rf->next_attacker = c->next_attacker;
    memcpy(rf->recent, c->recent, sizeof c->recent);
    rf->last_beat_idx = c->last_beat_idx, rf->rest_beat = c->rest_beat;
    rf->idle_beats = c->idle_beats;
}
// before the plans not started yet are dropped: the conductor's state back to the first of them's (or the job's under way)
static void chain_rewind(RhythmFight *rf)
{
    for (s32 i = 0; i < rf->qn; i++)
        if (i > 0 || !rf->playing) return chain_load(rf, &rf->q[(rf->qh + i) % RF_QUEUE].ch0);
    if (rf->job.active) chain_load(rf, &rf->job.ch0);
}

static void job_start(RhythmFight *rf)
{
    RfJob *j = &rf->job;
    memset(j, 0, sizeof *j);
    chain_save(rf, &j->ch0);
    j->work0 = rf->st.rollout_ticks;
    j->active = true;
    j->blow = -1;
    if (rf->bag_i >= rf->nbag) {   // the kinds in a shuffled bag: each one comes up once a round
        rf->nbag = 0;
        for (s32 k = 0; k < RFK_COUNT; k++)
            if (rf->cfg.kinds & (1u << k)) rf->kind_bag[rf->nbag++] = k;
        for (s32 i = rf->nbag - 1; i > 0; i--) {
            const s32 k = (s32)(rnd(rf) % (u32)(i + 1)), t = rf->kind_bag[i];
            rf->kind_bag[i] = rf->kind_bag[k], rf->kind_bag[k] = t;
        }
        rf->bag_i = 0;
    }
    j->kind = (u8)rf->kind_bag[rf->bag_i];
    j->attacker = j->pref_attacker = rf->next_attacker;
    if (rf->cfg.list) {   // the next target on the list; the first one that can be reached when it can't (a skipped one)
        if (!rf->ntg) return (void)(rf->filler ? (j->tail = true) : (j->active = false));   // (no targets yet: filler, or nothing)
        s64 bi = rf->last_beat_idx >= 0 ? rf->last_beat_idx + 1 : beat_index_ge(rf, rf->base_tick + 2);
        if (bi >= (s64)rf->ntg) return (void)(rf->filler ? (j->tail = true) : (j->active = false));   // (past the last target: filler, or nothing)
        sim_load(rf->scratch, rf->base);
        if (!ft_alive(rf, &rf->scratch->world, 0) || !ft_alive(rf, &rf->scratch->world, 1)) {   // (a fighter KO'd: neutral until both are back)
            j->hold = true, j->hold_end = rf->base_tick + 30;
            return;
        }
        s64 tb = rf_beat_tick(rf, bi);
        j->blow = blow_at(rf, tb);
        while (j->blow >= 0 && blow_known(rf, j->blow) == -1) {   // a tie: no blow (the target skipped)
            rf->last_beat_idx = bi++;
            if (bi >= (s64)rf->ntg) return (void)(rf->filler ? (j->tail = true) : (j->active = false));
            tb = rf_beat_tick(rf, bi);
            j->blow = blow_at(rf, tb);
        }
        if (j->blow >= 0 && blow_known(rf, j->blow) == -3) {   // known to this plan, not given yet: nothing until the mode gives it
            j->beat = tb;
            j->wait = true;
            return;
        }
        if (j->blow >= 0 && blow_known(rf, j->blow) == -2) {   // not known to this plan: neutral play up to RF_BLOW_NEED before the blow, then short holds
            j->beat = tb;
            s64 e = tb - RF_BLOW_NEED;
            if (tb - rf->base_tick > RF_BLOW_NEED + 4) {
                if (rf->filler && e - rf->base_tick > RF_FILL_SEG_MAX + RF_FILL_SEG_MIN) e = rf->base_tick + frange(rf, RF_FILL_SEG_MIN, RF_FILL_SEG_MAX) - 1;
            } else
                e = rf->base_tick + 6 < tb - 2 ? rf->base_tick + 6 : tb - 2;
            j->hold = true, j->hold_end = e;
            return;
        }
        if (j->blow >= 0) {   // the winner's blow: its attacker, a hit; the loser's percent patched into the base when a plan holds (consider)
            j->beat = tb;
            j->kind = RFK_HIT;
            j->attacker = j->pref_attacker = (u8)rf->bl[j->blow].winner;
            memcpy(rf->base0, rf->base, rf->basen);
            probe_ready(rf, j);
            job_setup(rf);
            return;
        }
        if (tb - rf->base_tick > RF_REST_GAP || (rf->filler && rf->rest_beat == tb && tb - rf->base_tick > RF_REST_LEAD)) {   // a far one: a rest first
            j->beat = tb;                                                                                                       // (no probe needed)
            j->rest = true;
            rf->rest_beat = tb;   // (with filler a rest is several segments: they go on until RF_REST_LEAD before it)
            return;
        }
        probe_ready(rf, j);
        const s64 earliest = rf->base_tick + (j->ready[0] < j->ready[1] ? j->ready[0] : j->ready[1]) + 2;
        if (rf_beat_tick(rf, bi) < earliest) {
            if (rf->last_beat_idx >= 0) j->missed = true;
            bi = beat_index_ge(rf, earliest);
            if (bi >= (s64)rf->ntg) return (void)(j->active = false);
            if (blow_at(rf, rf_beat_tick(rf, bi)) >= 0) {   // (skipped up to a blow: the blow's own job, as if the targets before it were taken)
                const RfChain c0 = j->ch0;
                rf->last_beat_idx = bi - 1;
                job_start(rf);
                rf->job.ch0 = c0;
                return;
            }
        }
        j->beat = rf_beat_tick(rf, bi);
        if (j->beat - rf->base_tick > RF_REST_GAP) return (void)(j->rest = true, rf->rest_beat = j->beat);
        job_setup(rf);
        return;
    }
    probe_ready(rf, j);
    // the beat wanted: `every` beats after the previous exchange's (the next one by default), the first one reachable at all otherwise
    const s32 every = rf->cfg.every > 0 ? rf->cfg.every : 1;
    s64 bi = rf->last_beat_idx >= 0 ? rf->last_beat_idx + every : beat_index_ge(rf, rf->base_tick + 2);
    const s64 earliest = rf->base_tick + (j->ready[0] < j->ready[1] ? j->ready[0] : j->ready[1]) + 2;   // (a beat before that can't be reached)
    if (rf_beat_tick(rf, bi) < earliest) {
        if (rf->last_beat_idx >= 0) j->missed = true;
        bi = beat_index_ge(rf, earliest);
    }
    j->beat = rf_beat_tick(rf, bi);
    job_setup(rf);
}

// the plan the job settles for when nothing lands: both fighters neutral to the wanted beat (a beat with no contact)
static void rebirth_tap(RhythmFight *rf, RfPlan *p);
static void idle_plan(RhythmFight *rf, RfJob *j)
{
    RfPlan *p = &j->out;
    memset(p, 0, sizeof *p);
    p->t0 = rf->base_tick;
    p->beat = p->contact = j->beat;
    p->idle = true, p->missed = true;
    p->kind = RFK_HIT, p->attacker = j->pref_attacker;
    p->move_a = p->move_d = RF_NO_MOVE;
    if (!fill_segment(rf, p)) rebirth_tap(rf, p), finish(rf, p);   // (filler: the beat with no contact isn't stood through; a revived fighter steps off)
    j->have_out = true;
}

// a fighter KO'd waiting on the revival platform: down, to drop at once (a plain neutral script otherwise)
static void rebirth_tap(RhythmFight *rf, RfPlan *p)
{
    sim_load(rf->scratch, rf->base);
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = ft(&rf->scratch->world, pt);
        if (e && rf->g->is_rebirth_wait(e) && p->contact - p->t0 >= 3) {
            RfScript *s = &p->sc;
            SET(pt, 1, sy, -127);
            SET(pt, 2, sy, -127);
        }
    }
}

// (list mode) a rest: both neutral up to RF_REST_LEAD ticks before the far target (at most a script's length); then that target is planned.
// With filler (j->tail: past the last target, or no targets yet) one segment of neutral play (RF_FILL_SEG_MIN..MAX ticks), the rest's
// segments ending exactly RF_REST_LEAD before the target.
static void rest_plan(RhythmFight *rf, RfJob *j)
{
    RfPlan *p = &j->out;
    memset(p, 0, sizeof *p);
    p->t0 = rf->base_tick;
    s64 end = j->hold ? j->hold_end : j->tail ? rf->base_tick + RF_SCRIPT_MAX : j->beat - RF_REST_LEAD;
    if (rf->filler && !j->hold) {   // (a segment; the one before the rest's end takes the remainder when less than a segment would be left)
        const s64 seg = rf->base_tick + frange(rf, RF_FILL_SEG_MIN, RF_FILL_SEG_MAX) - 1;
        if (end - seg >= RF_FILL_SEG_MIN) end = seg;
    }
    if (end > rf->base_tick + RF_SCRIPT_MAX - 2) end = rf->base_tick + RF_SCRIPT_MAX - 2;
    if (end < rf->base_tick) end = rf->base_tick;
    p->beat = p->contact = end;
    p->idle = p->rest = true;
    p->kind = RFK_HIT, p->attacker = j->pref_attacker;
    p->move_a = p->move_d = RF_NO_MOVE;
    if (rf->filler) {
        rf->st.fill_segments++;
        if (!fill_segment(rf, p)) rf->st.fill_plain++, rebirth_tap(rf, p), finish(rf, p);
    } else
        rebirth_tap(rf, p), finish(rf, p);
    j->have_out = true;
}

// nothing for this attacker / beat: the other attacker, then the next beat (a missed one), then idle
static void escalate(RhythmFight *rf, RfJob *j)
{
    if (getenv("RF_DEBUG")) {
        sim_load(rf->scratch, rf->base);
        const World *w = &rf->scratch->world;
        fprintf(stderr, "rf:   escalate @%lld: %s by P%u for beat %lld: %d fits of %d cands x %d dms (refused: off %u lost %u late %u other %u shift %u); ready %d %d ground %d %d at x %.1f %.1f (air %d %d, face %d %d); states %d %d hitlag %d %d\n",
                (long long)rf->base_tick, kKindName[j->kind], (unsigned)j->attacker + 1, (long long)j->beat, (int)j->nfit, (int)j->nc, (int)j->ndm, j->why[0], j->why[1], j->why[2], j->why[3], j->why[4], (int)j->ready[0], (int)j->ready[1],
                (int)j->gready[0], (int)j->gready[1],
                (double)j->rx[0], (double)j->rx[1], (int)j->rair[0], (int)j->rair[1], (int)j->rface[0], (int)j->rface[1], ft(w, 0)->sm.id, ft(w, 1)->sm.id, (int)ft(w, 0)->fighter.hitlag,
                (int)ft(w, 1)->fighter.hitlag);
    }
    if (j->blow >= 0) {   // a blow: the winner's or none (no other attacker, no later beat)
        idle_plan(rf, j);
        j->active = false;
        return;
    }
    if (!j->swapped) {
        j->swapped = true;
        j->attacker = (u8)(1 - j->attacker);
    } else if (j->target_try < 1) {
        j->target_try++;
        j->swapped = false;
        j->attacker = j->pref_attacker;
        j->missed = true;
        const s64 nb = rf_beat_tick(rf, beat_index_of(rf, j->beat) + 1);
        if (rf->cfg.list && nb < RF_FAR && blow_at(rf, nb) >= 0) {   // (the next target is a critical blow: it isn't taken for an ordinary exchange)
            idle_plan(rf, j);
            j->active = false;
            return;
        }
        j->beat = nb;
        if (rf->cfg.list && j->beat >= RF_FAR) {   // (no target after it: nothing more to plan)
            j->active = false, j->have_out = false;
            return;
        }
        if (rf->cfg.list && j->beat - rf->base_tick > RF_REST_GAP) {   // (the next target is far: a rest up to it instead)
            rest_plan(rf, j);
            j->active = false;
            return;
        }
    } else {
        idle_plan(rf, j);
        j->active = false;
        return;
    }
    job_setup(rf);
}

// a plan that holds is a candidate: the best aftermath of the first RF_PICK is kept (true: enough have been seen)
static bool consider(RhythmFight *rf, RfJob *j, s32 fi, s32 ri)
{
    if (j->blow >= 0) {   // a blow: the first plan that holds at the strongest percent level (the base patched with it), taken at once
        RfPlan *p = &j->out;
        p->blow = (u8)(j->blow + 1), p->blow_loser = (u8)(1 - j->attacker);
        for (s32 k = rf->bl[j->blow].ko ? 0 : RF_BLOW_KO_LEVELS; k < RF_BLOW_LEVELS; k++) {
            sim_load(rf->scratch, rf->base0);
            set_pct(&rf->scratch->world, p->blow_loser, kBlowPct[k]);
            sim_save(rf->scratch, rf->base), rf->base_gen++;
            p->blow_pct = kBlowPct[k];
            p->blow_ko = k < RF_BLOW_KO_LEVELS;
            const bool held = finish(rf, p);
            if (!held && p->bad_contact) break;   // (no level changes what comes before the hit)
            if (held) {
                sim_load(rf->scratch, rf->base);
                rf->base_sum = sim_checksum(rf->scratch);
                j->best = *p, j->best_fi = fi, j->best_ri = ri, j->have_best = true;
                return true;
            }
        }
        memcpy(rf->base, rf->base0, rf->basen), rf->base_gen++;
        return false;
    }
    if (!finish(rf, &j->out)) return false;
    if (!j->have_best || j->out.after > j->best.after) j->best = j->out, j->best_fi = fi, j->best_ri = ri, j->have_best = true;
    return ++j->nacc >= RF_PICK && j->best.good;
}

// the chosen plan again (its end into nbase), aligned to its hit sound's peak when asked
static void conclude(RhythmFight *rf, RfJob *j)
{
    j->out = j->best;
    finish(rf, &j->out);
    if (rf->cfg.align_peaks) {
        const RfFit f = j->fit[j->best_fi];
        static RfPlan q;   // (a plan is large; the job is single-threaded)
        q = j->out;
        if (align(rf, j, &f, j->best_ri, &q)) j->out = q;
        else if (q.align_failed) {   // (the aligned attempt overwrote nbase: the beat's plan again)
            j->out.align_failed = true;
            finish(rf, &j->out);
        }
    }
    decorate(rf, &j->out);   // (filler in the exchange's waits, when it still lands)
    j->have_out = true;
    j->active = false;
}

// no good plan among the fitted attacks: fit more candidates (the next ones of the list) and try those too
static bool more_fits(RfJob *j)
{
    if ((j->have_best && j->best.good) || j->fits_want >= RF_MAX_FITS || j->ci >= j->nc) return false;
    j->fits_want = j->fits_want + RF_FITS_WANT > RF_MAX_FITS ? RF_MAX_FITS : j->fits_want + RF_FITS_WANT;
    j->try_fits += RF_TRY_FITS;
    j->phase = 0;
    return true;
}

// work until done or the rollout budget is spent (0: no limit)
static bool job_run(RhythmFight *rf, s64 budget)
{
    RfJob *j = &rf->job;
    const u64 t0 = rf->st.rollout_ticks;
    if (j->active && j->wait) {   // a blow's winner known to this plan but not given yet: nothing until it is (budget 0: the queue ran dry, a short hold)
        if (rf->bl[j->blow].winner >= -1) {
            const RfChain c0 = j->ch0;   // (the same job, started again: its start state is the first start's)
            job_start(rf);
            j->ch0 = c0;
        } else if (budget == 0) {
            j->hold = true, j->hold_end = rf->base_tick + 6 < j->beat - 2 ? rf->base_tick + 6 : j->beat - 2;
            rf->st.blow_late++;
        } else
            return false;
    }
    if (j->active && (j->rest || j->tail || j->hold)) {
        rest_plan(rf, j);
        j->active = false;
        return true;
    }
    while (j->active) {
        const u64 cap = rf->job_cap;
        if (cap && j->blow < 0 && rf->st.rollout_ticks - j->work0 > cap) {   // (the game's cap on a search)
            rf->st.capped++;
            if (j->have_best) conclude(rf, j);
            else idle_plan(rf, j), j->active = false;
            break;
        }
        if (j->phase == 0) {   // fit the candidates against the defender's movements
            if (j->ci < j->nc && j->nfit < j->fits_want) {
                RfFit f;
                if (fit_attack(rf, j, &j->c[j->ci], &j->dms[j->di], j->target, &f)) f.score = 0.0F, j->fit[j->nfit++] = f;
                j->ci++;
            } else if (j->nfit < 2 && j->di + 1 < j->ndm) {
                j->di++, j->ci = 0;
            } else {
                j->phase = 1, j->ri = 0;
            }
        } else if (j->phase == 1) {
            if (j->nfit == 0) {
                escalate(rf, j);
                continue;
            }
            if (j->kind == RFK_HIT || j->fb_mode) {   // a hit, or the kind had no plan: the fitted attacks as hits
                if (j->oi >= j->nfit) {
                    if (more_fits(j)) continue;
                    if (j->have_best) conclude(rf, j);
                    else escalate(rf, j);
                    continue;
                }
                const s32 fi = j->oi++;
                const u8 k = j->kind;
                j->kind = RFK_HIT;
                plan_init(rf, j, &j->fit[fi], &j->out);
                j->out.fallback = k != RFK_HIT;
                j->out.kind = k;
                j->kind = k;
                if (consider(rf, j, fi, -1)) conclude(rf, j);
                continue;
            }
            if (j->oi >= j->nfit || j->oi >= j->try_fits) {
                if (more_fits(j)) continue;
                if (j->have_best) conclude(rf, j);
                else j->fb_mode = true, j->oi = 0;
                continue;
            }
            bool more = false;
            const s32 fi = j->oi;
            if (try_response(rf, j, &j->fit[fi], j->ri, &j->out, &more) && finish(rf, &j->out)) {
                if (!j->have_best || j->out.after > j->best.after) j->best = j->out, j->best_fi = fi, j->best_ri = j->ri, j->have_best = true;
                if (++j->nacc >= RF_PICK && j->best.good) {
                    conclude(rf, j);
                    continue;
                }
                more = false;   // (the next fitted attack: a different exchange)
            }
            if (more) j->ri++;
            else j->oi++, j->ri = 0;
        }
        if (budget > 0 && (s64)(rf->st.rollout_ticks - t0) >= budget) return false;
    }
    return true;
}

// --- patches: the percent reset and the last resort -----------------------------------------------------------------------

static void patch_percent(World *w)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER) {
            w->entities[i].fighter.percent = 0.0F;
            memset(&w->entities[i].hit.stale, 0, sizeof w->entities[i].hit.stale);
        }
}
static bool patch_pos(const RhythmFight *rf, Sim *s)
{
    const f32 x = RF_SK(rf, RF_START_X) / rf->k, y = rf->g->floor_y / rf->k;   // (game units)
    const bool a = sim_place_fighter(s, 0, -x, y, 1);
    const bool b = sim_place_fighter(s, 1, x, y, -1);
    return a && b;
}

// the scratch holds the next exchange's start: patch it when a percent is past the limit, or (the last resort, a teleport) when a fighter is lost
// off the stage or the conductor has idled too long
static void base_patch(RhythmFight *rf, bool *pct, bool *pos)
{
    World *w = &rf->scratch->world;
    *pct = *pos = false;
    const Entity *a = ft(w, 0), *b = ft(w, 1);
    if (a->fighter.percent > rf->cfg.heal_pct || b->fighter.percent > rf->cfg.heal_pct) patch_percent(w), *pct = true;
    const bool lost = ft_alive(rf, w, 0) && ft_alive(rf, w, 1) && (fabsf(px(rf, a)) > RF_SK(rf, RF_LOST_X) || fabsf(px(rf, b)) > RF_SK(rf, RF_LOST_X) || py(rf, a) < -6.0F || py(rf, b) < -6.0F);
    if (lost || (rf->idle_beats >= RF_MAX_IDLE && ft_alive(rf, w, 0) && ft_alive(rf, w, 1))) {
        if (getenv("RF_DEBUG"))
            fprintf(stderr, "rf: last-resort reset @%llu: positions %.1f,%.1f %.1f,%.1f, idle beats %d\n", (unsigned long long)w->tick, (double)px(rf, a), (double)py(rf, a),
                    (double)px(rf, b), (double)py(rf, b), (int)rf->idle_beats);
        *pos = patch_pos(rf, rf->scratch);
        rf->idle_beats = 0;
    }
}

// the job's plan is made: queue it, and its end (nbase) becomes the base the next one starts from
static void push_plan(RhythmFight *rf)
{
    RfPlan *p = &rf->q[(rf->qh + rf->qn) % RF_QUEUE];
    *p = rf->job.out;
    p->ch0 = rf->job.ch0;
    if (rf->joblog)   // (RF_JOBLOG: each plan's base tick, its search's rollout ticks and its kind, on stderr)
        fprintf(stderr, "rfjob %lld %llu %s%s%s%s\n", (long long)rf->base_tick, (unsigned long long)(rf->st.rollout_ticks - rf->job.work0), p->rest ? "rest" : p->idle ? "idle" : kKindName[p->kind],
                p->fallback ? "(fb)" : "", p->missed ? "(missed)" : "", p->blow ? "(blow)" : "");
    p->sum = rf->base_sum;
    p->patch_pct = rf->base_pct, p->patch_pos = rf->base_pos;
    rf->qn++;
    rf->st.plans++;
    if (p->blow) {   // (the blow's planning time: live ticks from the winner's decision to its plan)
        const s64 k = p->blow - 1, dt = rf->last_T - rf->bl[k].known_T;
        if (dt > (s64)rf->st.blow_plan_max) rf->st.blow_plan_max = (u32)dt;
        if (k < 8) rf->st.blow_move[k] = p->move_a, rf->st.blow_pct[k] = (u16)p->blow_pct;
    }
    if (p->rest) {   // (a rest: no beat taken, nothing counted)
    } else if (!p->idle) {
        rf->last_beat_idx = beat_index_of(rf, p->beat);
        rf->recent[0] = rf->recent[1], rf->recent[1] = rf->recent[2], rf->recent[2] = p->move_a;
        rf->next_attacker = (u8)(1 - p->attacker);
        if (!p->fallback) rf->bag_i++;   // (a kind that fell back to a hit comes up again next)
        rf->idle_beats = 0;
    } else {
        rf->last_beat_idx = beat_index_of(rf, p->beat);
        rf->idle_beats++;
    }
    sim_load(rf->scratch, rf->nbase);
    bool pct, pos;
    base_patch(rf, &pct, &pos);
    sim_save(rf->scratch, rf->base), rf->base_gen++;
    rf->base_tick = p->contact + 1;
    rf->base_sum = sim_checksum(rf->scratch);
    rf->base_pct = pct, rf->base_pos = pos;
}

// --- the pack: the game's (RfGameOps.apply_pack: rf_<game>.c) ------------------------------------------------------------------------

static u32 rf_cancels(const RhythmFight *rf) { return rf->g->cancels ? rf->g->cancels() : 0; }

// --- the hit sound's peak on the beat -------------------------------------------------------------------------------------

// cfg.align_peaks: the plan's contact sound (the loudest one with a known lead) peaks `lead_ms` after its tick starts, so the contact moves that
// many ticks (rounded) before the beat: the same attack and response fitted to the earlier tick. Dodges have no hit sound. With snap_peaks the
// ticks are rounded up and the app delays the sound by the rest (snap_ms), so its peak is on the beat to the sample, never early.
static bool align(RhythmFight *rf, RfJob *j, const RfFit *f, s32 ri, RfPlan *p)
{
    p->lead = 0;
    p->align_failed = false;
    p->snap_sfx = 0, p->snap_ms = 0.0F;
    if (p->kind == RFK_SPOT || p->kind == RFK_ROLL) return false;
    f32 lead_ms = -1.0F;
    const u32 id = rf_hit_sound(rf, p);
    for (u32 k = 0; k < rf->nsnd; k++)
        if (id && rf->snd[k].id == id) lead_ms = rf->snd[k].lead_ms;
    if (lead_ms < 0.0F) return false;   // (a sound not measured yet: the contact stays on the beat)
    const s32 k = rf->cfg.snap_peaks ? (s32)ceilf(lead_ms * 60.0F / 1000.0F) : (s32)floorf(lead_ms * 60.0F / 1000.0F + 0.5F);
    if (k <= 0) return false;
    RfFit g;
    const bool fb = p->fallback;
    const u8 kind = j->kind;
    if (fb) j->kind = RFK_HIT;
    bool ok = fit_attack(rf, j, &f->a, &f->dm, f->target - k, &g);
    if (ok) {
        bool more;
        if (ri >= 0 && !fb) ok = try_response(rf, j, &g, ri, p, &more);
        else plan_init(rf, j, &g, p);
    }
    j->kind = kind;
    if (ok) {
        p->kind = kind, p->fallback = fb, p->beat = j->beat, p->contact = g.target, p->lead = k;
        ok = finish(rf, p);
    }
    p->align_failed = !ok;
    if (ok && rf->cfg.snap_peaks) p->snap_sfx = id, p->snap_ms = (f32)k * 1000.0F / 60.0F - lead_ms;
    return ok;
}

// --- the live loop -----------------------------------------------------------------------------------------------------------

static void log_exchange(RhythmFight *rf, const RfPlan *p)
{
    if (rf->nex >= RF_LOG_MAX) {
        rf->cur_ex = -1;
        return;
    }
    RfExchange *x = &rf->ex[rf->nex];
    memset(x, 0, sizeof *x);
    x->beat = (u32)p->beat;
    x->lead = (s8)p->lead;
    x->align_failed = p->align_failed;
    x->snap_sfx = p->snap_sfx, x->snap_ms = p->snap_ms;
    x->sfx = p->nsfx ? p->sfx[0] : 0;
    x->hit_sfx = p->kind == RFK_SPOT || p->kind == RFK_ROLL ? 0 : rf_hit_sound(rf, p);
    s64 bt;
    x->blob_sfx = rf_blob_sound(rf, p, &bt, &x->blob_slot);
    x->blob_dt = (s8)(bt - p->contact);
    x->offset = RF_NO_CONTACT;
    x->kind = p->fallback ? RFK_HIT : p->kind;
    x->seen = RFK_COUNT;
    x->attacker = p->attacker;
    x->move_a = p->move_a, x->move_d = p->move_d;
    x->mov_a = p->mov_a, x->mov_d = p->mov_d;
    x->missed = p->missed, x->fallback = p->fallback, x->idle = p->idle;
    x->teleport = p->patch_pos;
    x->launch = p->launch, x->air = p->air, x->aerial = p->aerial;
    x->t0 = (u32)p->t0;
    x->gap0 = p->gap0, x->travel_a = p->travel_a, x->travel_d = p->travel_d;
    x->peak_ms = NAN;
    x->blow = p->blow;
    rf->cur_ex = (s32)rf->nex++;
}

// the live step that just ran (World.tick - 1): its contacts against the playing exchange
static void observe(RhythmFight *rf, const World *w)
{
    if (rf->cur_ex < 0) return;
    RfExchange *x = &rf->ex[rf->cur_ex];
    if (x->idle) return;
    const s64 t = (s64)w->tick - 1;
    const s32 a = x->attacker, d = 1 - a;
    const u32 f = scan(w, a, d);
    if (t == (s64)x->beat - x->lead) {
        const Entity *de = ft(w, d);
        if ((f & EV_HIT_AD) && (f & EV_HIT_DA)) x->seen = RFK_TRADE;
        else if (f & EV_CLANK) x->seen = RFK_CLANK;
        else if (f & EV_SHIELD_AD) x->seen = RFK_SHIELD;
        else if (f & EV_HIT_AD) x->seen = RFK_HIT;
        else if (de && intangible(rf, de) && hitbox_active(ft(w, a)))   // (the game's dodge: Melee's air dodge is either, the one planned)
            x->seen = (u8)rf->g->dodge_seen(de, x->kind);
        if (x->seen != RFK_COUNT) x->contact = (u32)t, x->offset = (s16)(t - (s64)x->beat);
        else if (getenv("RF_DEBUG"))
            fprintf(stderr, "rf: exchange at %lld (%s): nothing at the beat: flags %x, attacker state %d hitlag %d, defender state %d pct %.1f/%.1f\n", (long long)t, kKindName[x->kind], f,
                    ft(w, a)->sm.id, (int)ft(w, a)->fighter.hitlag, de ? de->sm.id : -1, (double)ft(w, a)->fighter.percent, de ? (double)de->fighter.percent : 0.0);
    }
    if (x->offset == RF_NO_CONTACT && (f & (EV_HIT_AD | EV_HIT_DA | EV_CLANK | EV_SHIELD_AD))) {   // a contact off the beat
        x->contact = (u32)t;
        x->offset = (s16)(t - (s64)x->beat);
        x->seen = (f & EV_CLANK) ? RFK_CLANK : (f & EV_SHIELD_AD) ? RFK_SHIELD : ((f & EV_HIT_AD) && (f & EV_HIT_DA)) ? RFK_TRADE : RFK_HIT;
    }
}

static bool ensure_sim(RhythmFight *rf, const FSession *fs)
{
    if (rf->base) return true;
    rf->basen = sim_state_size(&fs->sim);
    rf->base = malloc(rf->basen);
    rf->nbase = malloc(rf->basen);
    rf->base0 = malloc(rf->basen);
    if (!rf->base || !rf->nbase || !rf->base0) return false;
    rf->base_gen = 1;
    rf->ck = ck_new(rf->basen);   // (none: every rollout from the base)
    sim_init(rf->scratch, fs->sim.assets, 1, fs->sim.entity_cap);
    sim_copy_context(rf->scratch, &fs->sim);   // (the pack and the players' input options: the plans step as the match does)
    rf->sink0 = rf->scratch->events;
    return true;
}

// (wall time: the stalls a live match sees)
static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec / 1e6;
}

// the live world becomes the base (the match's start, or after a checksum miss): the queue is dropped and planning starts from here
static void rebase_live(RhythmFight *rf, FSession *fs, bool first)
{
    World *w = &fs->sim.world;
    chain_rewind(rf);
    sim_save(&fs->sim, rf->base), rf->base_gen++;
    sim_load(rf->scratch, rf->base);
    bool pct = false, pos = false;
    if (ft_off(rf, &rf->scratch->world, 0, RF_SK(rf, RF_LOST_X)) || ft_off(rf, &rf->scratch->world, 1, RF_SK(rf, RF_LOST_X))) base_patch(rf, &pct, &pos);
    if (pos) patch_pos(rf, &fs->sim), rf->repositioned = true, rf->st.repositions++;
    if (pct || (!first && (ft(w, 0)->fighter.percent > rf->cfg.heal_pct || ft(w, 1)->fighter.percent > rf->cfg.heal_pct))) patch_percent(w), rf->st.percent_resets++;
    sim_save(&fs->sim, rf->base), rf->base_gen++;
    rf->base_tick = (s64)w->tick;
    rf->base_sum = sim_checksum(&fs->sim);
    rf->base_pct = rf->base_pos = false;
    rf->base_valid = true;
    rf->qn = 0, rf->playing = false;
    rf->cur_ex = -1;
    job_start(rf);
}

// New targets while a plan plays: it plays on, and the planning starts again from its end (the live world stepped through the rest of its
// script: the state the lookahead predicted for the tick after its contact, patched as push_plan patches it). So the first plan for the
// new targets has the playing plan's remaining ticks to be made in, not none.
static void requeue(RhythmFight *rf, FSession *fs)
{
    const RfPlan *p = &rf->q[rf->qh];
    sim_save(&fs->sim, rf->nbase);
    sim_load(rf->scratch, rf->nbase);
    for (s64 t = (s64)fs->sim.world.tick; t <= p->contact; t++) step_scratch(rf, &p->sc, (s32)(t - p->t0));
    bool pct, pos;
    base_patch(rf, &pct, &pos);
    sim_save(rf->scratch, rf->base), rf->base_gen++;
    rf->base_tick = p->contact + 1;
    rf->base_sum = sim_checksum(rf->scratch);
    rf->base_pct = pct, rf->base_pos = pos;
    rf->base_valid = true;
    job_start(rf);
}

// Final Destination's half-length (Melee units: its ledges at +-85.6), what the stage factor measures a stage's main floor against
#define RF_FD_HALF 85.6F

// The fight's game, from its two fighters (both the same game, one the registry has), its unit scale and its stage factor: the stage's main
// floor (its longest flat solid segment, canonical units) against Final Destination's, unless the game's table fixes it (Melee: 1).
static bool bind_game(RhythmFight *rf, const FSession *fs)
{
    const World *w = &fs->sim.world;
    const Entity *a = ft(w, 0), *b = ft(w, 1);
    if (!a || !b) return false;
    const RfGameOps *g = rf_game_ops(a->game);
    if (!g || b->game != a->game) {
        snprintf(rf->err, sizeof rf->err, "the rhythm fight plays two fighters of one game it knows (rf_games.c)");
        return false;
    }
    rf->g = g;
    rf->job_cap = getenv("RF_JOB_CAP") ? (u64)atoll(getenv("RF_JOB_CAP")) : g->job_cap;
    const MatchAssets *as = fs->sim.assets;
    const f32 k = as ? sm_game_scale(as, a->game, w->rules.xg_size) : g->unit;
    rf->k = k > 0.0F ? k : g->unit > 0.0F ? g->unit : 1.0F;
    rf->sk = g->stage_k;
    if (!(rf->sk > 0.0F)) {
        rf->sk = 1.0F;
        f32 best = -1.0F;
        const Stage *o = as ? &as->stage : NULL;
        const f32 ks = as ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
        for (s32 l = 0; o && l < stage_nlines_own(o); l++) {
            const StageLine *ln = &o->lines[l];
            if (ln->kind != SM_LINE_FLOOR) continue;
            for (s32 i = 0; i + 1 < ln->nverts; i++) {
                const StageVertex *v = &o->verts[ln->v0 + i], *n = v + 1;
                if ((v->flags & SM_SURF_PASS) || fabsf(n->pos.y - v->pos.y) > 0.1F * fabsf(n->pos.x - v->pos.x)) continue;
                const f32 d = fabsf(n->pos.x - v->pos.x) * ks;
                if (d > best) best = d;
            }
        }
        if (best > 0.0F) rf->sk = best * 0.5F / RF_FD_HALF;
    }
    if (getenv("RF_DEBUG"))
        fprintf(stderr, "rf: %s, unit %.4f, stage factor %.3f (%s), state %zu bytes\n", g->name, (double)rf->k, (double)rf->sk, g->stage_k > 0.0F ? "the table's" : "the main floor's", rf->basen);
    return true;
}

// --- the planner's thread (RfCo) ------------------------------------------------------------------------------------------

// the turn to `to` (0 the caller, 1 the planner), then wait until it comes back
static void co_pass(RfCo *c, s32 to)
{
    pthread_mutex_lock(&c->mu);
    c->turn = to;
    pthread_cond_broadcast(&c->cv);
    while (c->turn == to) pthread_cond_wait(&c->cv, &c->mu);
    pthread_mutex_unlock(&c->mu);
}

// the planner's turn: plans while the queue has room, until its time is spent (dry: until one plan is queued)
static void co_work(RhythmFight *rf)
{
    RfCo *c = rf->co;
    while (rf->job.active && rf->qn < RF_QUEUE) {
        if (!job_run(rf, c->dry ? 0 : INT64_MAX)) break;   // (a blow's winner not given yet: nothing to do)
        if (rf->job.have_out) push_plan(rf), job_start(rf);
        if (c->dry || now_ms() > c->deadline || atomic_load_explicit(&c->stop, memory_order_relaxed)) break;
    }
}

static void *co_main(void *u)
{
    RhythmFight *rf = u;
    RfCo *c = rf->co;
    pthread_mutex_lock(&c->mu);
    while (c->turn != 1) pthread_cond_wait(&c->cv, &c->mu);
    pthread_mutex_unlock(&c->mu);
    for (;;) {
        if (c->quit) break;
        if (setjmp(c->top) == 0) {
            c->in_job = true;
            co_work(rf);
        } else   // (the job dropped mid-rollout: the scratch's sink as it was; the caller rebases)
            rf->scratch->events = rf->sink0, c->abort = false;
        c->in_job = c->mid = false;
        co_pass(c, 0);
    }
    pthread_mutex_lock(&c->mu);
    c->turn = 0;
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->mu);
    return NULL;
}

static void co_start(RhythmFight *rf)
{
    if (rf->co || getenv("RF_NOTHREAD")) return;
    RfCo *c = calloc(1, sizeof *c);
    if (!c) return;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 16u << 20);   // (the sim's own frames, deep in a game's code)
    pthread_mutex_init(&c->mu, NULL);
    pthread_cond_init(&c->cv, NULL);
    rf->co = c;
    if (pthread_create(&c->th, &at, co_main, rf) != 0) {
        pthread_mutex_destroy(&c->mu), pthread_cond_destroy(&c->cv);
        free(c);
        rf->co = NULL;
    }
    pthread_attr_destroy(&at);
}

// an idle turn over (the planner back to waiting, the turn the caller's): first thing in every call that reads or writes the conductor
static void co_join(const RhythmFight *rf)
{
    RfCo *c = rf ? rf->co : NULL;
    if (!c || !c->async) return;
    atomic_store(&c->stop, true);
    pthread_mutex_lock(&c->mu);
    while (c->turn == 1) pthread_cond_wait(&c->cv, &c->mu);
    pthread_mutex_unlock(&c->mu);
    c->async = false;
    atomic_store(&c->stop, false);
    ((RhythmFight *)rf)->turbo_mark += rf_cancels(rf) - c->cancels0;
    const f64 ms = now_ms() - c->async_t0;
    ((RhythmFight *)rf)->st.idle_ms += ms;   // (the conductor is the caller's again: written here, as by every other call)
    if (ms >= 1.0) ((RhythmFight *)rf)->idle_T = rf->last_T;
}

bool rhythmfight_idle_begin(RhythmFight *rf)
{
    RfCo *c = rf ? rf->co : NULL;
    if (!c || c->async || !rf->started || !rf->job.active || rf->qn >= RF_QUEUE) return false;
    c->dry = false;
    c->deadline = now_ms() + RF_IDLE_MAX_MS;
    c->async_t0 = now_ms();
    c->cancels0 = rf_cancels(rf);
    atomic_store(&c->stop, false);
    c->async = true;
    pthread_mutex_lock(&c->mu);
    c->turn = 1;
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->mu);
    return true;
}

void rhythmfight_idle_end(RhythmFight *rf) { co_join(rf); }

// the job dropped (before a rebase or new targets): a planner stopped in the middle of one leaves it
static void co_drop(RhythmFight *rf)
{
    co_join(rf);
    RfCo *c = rf->co;
    if (!c || !c->mid) return;
    c->abort = true;
    co_pass(c, 1);
}

static void co_stop(RhythmFight *rf)
{
    co_join(rf);
    RfCo *c = rf->co;
    if (!c) return;
    co_drop(rf);
    c->quit = true;
    co_pass(c, 1);
    pthread_join(c->th, NULL);
    pthread_mutex_destroy(&c->mu), pthread_cond_destroy(&c->cv);
    free(c);
    rf->co = NULL;
}

// Planning on this tick: `ms` of the planner's time (the caller's thread without it: cfg.budget rollout ticks); dry, until a plan is queued
// (one is due now). True: a plan was queued.
static bool plan_some(RhythmFight *rf, f64 ms, bool dry)
{
    co_join(rf);
    const s32 qn0 = rf->qn;
    co_start(rf);
    RfCo *c = rf->co;
    if (c) {
        c->deadline = now_ms() + ms, c->dry = dry;
        co_pass(c, 1);
    } else if (job_run(rf, dry ? 0 : rf->cfg.budget) && rf->job.have_out)
        push_plan(rf), job_start(rf);
    return rf->qn > qn0;
}

void rhythmfight_step(RhythmFight *rf, FSession *fs, PadFrame out[2])
{
    co_join(rf);
    memset(out, 0, 2 * sizeof *out);
    rf->repositioned = false;
    World *w = &fs->sim.world;
    if (rf->err[0] || fs->st.phase != SESSION_MATCH || w->nentities < 2) return;
    if (!ensure_sim(rf, fs)) {
        snprintf(rf->err, sizeof rf->err, "no memory");
        return;
    }
    const f64 c0 = now_ms();
    bool start_step = false;   // (the start's measuring is counted on its own)
    const s64 T = (s64)w->tick;
    rf->last_T = T;
    if (rf->cfg.pack_turbo) rf->st.cancels += rf_cancels(rf) - rf->turbo_mark;
    if (!rf->started) {   // the countdown is over and both stand: the pack goes on, the startups are measured, the first plan starts now
        if (!(w->tick > w->go_tick + 30) || !bind_game(rf, fs) || !ft_free(rf, w, 0) || !ft_free(rf, w, 1)) return;
        const f64 s0 = now_ms();
        start_step = true;
        rf->started = true;
        rf->cfg.kinds = rf->cfg.kinds & rf->g->kinds ? rf->cfg.kinds & rf->g->kinds : rf->g->kinds;   // (the kinds the game has)
        rf->g->apply_pack(&rf->cfg, w);
        sim_save(&fs->sim, rf->base), rf->base_gen++;
        rf->base_tick = T;
        for (s32 pt = 0; pt < 2; pt++) {
            for (s32 m = 0; m < M_COUNT; m++) rf->startup[pt][m] = measure_startup(rf, pt, m);
            rf->jumpsquat[pt] = measure_jumpsquat(rf, pt);
            measure_dash(rf, pt);
            measure_hop(rf, pt);
        }
        rebase_live(rf, fs, true);
        rf->relist = false;
        rf->st.start_ms = now_ms() - s0;
    }
    if (rf->relist) {   // (list mode: new targets) the queue dropped, planning again from here (from the playing plan's end when one plays)
        rf->relist = false;
        co_drop(rf);
        if (rf->qn > 0 && rf->playing && T <= rf->q[rf->qh].contact) requeue(rf, fs);
        else rebase_live(rf, fs, false);
    }
    observe(rf, w);
    // the playing plan is over once its contact has passed: the next one in the queue starts on the tick after it
    if (rf->qn > 0 && rf->playing && T > rf->q[rf->qh].contact) {
        rf->qh = (rf->qh + 1) % RF_QUEUE, rf->qn--;
        rf->playing = false;
    }
    if (rf->qn == 0 && rf->job.active && rf->base_tick == T) {   // nothing queued for this tick: finish the job now
        const f64 p0 = now_ms();
        plan_some(rf, 0.0, true);
        const f64 ms = now_ms() - p0;
        if (ms > rf->st.plan_ms_max) rf->st.plan_ms_max = ms;
        if (ms > rf->st.late_ms_max) rf->st.late_ms_max = ms;
        if (rf->st.plans > 0) rf->st.late_plans++;
    }
    if (rf->qn > 0 && !rf->playing && rf->q[rf->qh].t0 == T) {
        RfPlan *p = &rf->q[rf->qh];
        if (p->patch_pct) patch_percent(w), rf->st.percent_resets++;
        if (p->patch_pos) patch_pos(rf, &fs->sim), rf->repositioned = true, rf->st.repositions++;
        if (p->blow) set_pct(w, p->blow_loser, p->blow_pct);   // (a critical blow: the loser's percent, as planned)
        if (sim_checksum(&fs->sim) != p->sum) {   // the predicted state isn't the live one: plan again from the live state
            rf->st.checksum_miss++;
            if (getenv("RF_DEBUG")) fprintf(stderr, "rf: checksum miss @%lld\n", (long long)T);
            co_drop(rf);
            rebase_live(rf, fs, false);
            const f64 p0 = now_ms();
            plan_some(rf, 0.0, true);
            if (now_ms() - p0 > rf->st.late_ms_max) rf->st.late_ms_max = now_ms() - p0;
            p = &rf->q[rf->qh];
        }
        rf->playing = true;
        if (p->rest) rf->cur_ex = -1;   // (a rest isn't an exchange)
        else log_exchange(rf, p);
        if (getenv("RF_DEBUG"))
            fprintf(stderr, "rf: play @%lld: %s%s by P%u, %s %s / %s, beat %lld contact %lld (%s)\n", (long long)p->t0, p->idle ? "idle" : kKindName[p->kind], p->fallback ? "(fb)" : "",
                    (unsigned)p->attacker + 1, kMovName[p->mov_a], p->move_a < M_COUNT ? kMoveName[p->move_a] : "-", p->move_d < M_COUNT ? kMoveName[p->move_d] : "-", (long long)p->beat,
                    (long long)p->contact, p->missed ? "missed" : "");
    }
    // plan ahead: a slice of the budget while the queue has room
    if (rf->job.active && rf->qn < RF_QUEUE) {
        const f64 p0 = now_ms();
        // (the planner's time: budget_ms, up to budget_max_ms as the queue's ticks left run out)
        const s64 slack = rf->base_tick - T;
        f64 give = T - rf->idle_T < 30 && rf->cfg.budget_ms > RF_BUDGET_IDLE_MS ? RF_BUDGET_IDLE_MS : (f64)rf->cfg.budget_ms;
        if (slack < RF_SLACK_FULL) give += (f64)(rf->cfg.budget_max_ms - rf->cfg.budget_ms) * (f64)(RF_SLACK_FULL - (slack > 0 ? slack : 0)) / RF_SLACK_FULL;
        plan_some(rf, give, false);
        const f64 ms = now_ms() - p0;
        if (ms > rf->st.plan_ms_max) rf->st.plan_ms_max = ms;
    }
    if (rf->qn > 0 && rf->playing) {
        const RfPlan *p = &rf->q[rf->qh];
        const s64 i = T - p->t0;
        if (i >= 0 && i < p->sc.n) out[0] = p->sc.p[0][i], out[1] = p->sc.p[1][i];
    }
    rf->st.ticks++;
    const f64 ms = now_ms() - c0 - (start_step ? rf->st.start_ms : 0.0);
    rf->st.plan_ms_total += ms;
    if (ms > rf->st.step_ms_max) rf->st.step_ms_max = ms, rf->st.step_max_tick = (u64)T;
    rf->st.steps_over_frame += ms > 1000.0 / 60.0;
    rf->st.steps_over_20 += ms > 20.0;
    rf->st.steps_over_33 += ms > 33.3;
    static FILE *slog;   // (RF_STEPLOG=path: each step's tick and wall ms, the frame-time log of the planner)
    static s32 slog_on = -1;
    if (slog_on < 0) slog_on = getenv("RF_STEPLOG") != NULL, slog = slog_on ? fopen(getenv("RF_STEPLOG"), "w") : NULL;
    if (slog) fprintf(slog, "%lld %.3f %d\n", (long long)T, ms, (int)rf->qn);
    rf->turbo_mark = rf_cancels(rf);
}

f32 rhythmfight_snap_delay(const RhythmFight *rf, u64 tick, u32 sfx)
{
    co_join(rf);
    if (!rf || !sfx) return 0.0F;
    for (s32 i = 0; i < rf->qn; i++) {
        const RfPlan *p = &rf->q[(rf->qh + i) % RF_QUEUE];
        if (!p->idle && (u64)p->contact == tick && p->snap_sfx == sfx) return p->snap_ms;
    }
    for (u32 i = rf->nex > 4 ? rf->nex - 4 : 0; i < rf->nex; i++)
        if (!rf->ex[i].idle && (u64)((s64)rf->ex[i].beat - rf->ex[i].lead) == tick && rf->ex[i].snap_sfx == sfx) return rf->ex[i].snap_ms;
    return 0.0F;
}

s32 rhythmfight_blob_pick(const RhythmFight *rf, u64 tick, u32 sfx, u32 flags, RfBlobState *st, u64 *target)
{
    co_join(rf);
    if (!rf || !st || (flags & (4u | 8u))) return 0;   // (a voice line or a step: never a blob)
    if (st->tick != tick + 1u) st->tick = tick + 1u, st->slot = 0;
    const u32 slot = st->slot++;   // (this sound's place on its tick, as the lookahead counted: rf_blob_sound)
    // the planned contacts around `tick` (still queued, or one of the last few played) whose blob isn't chosen yet: the one whose pick this is
    // (its id, or another sound in its place on its tick), else the nearest one whose pick's tick has passed (or that has none) and `tick` is
    // near: a fallback
    s64 fc = -1, fbeat = 0, best = 1 << 20;
    for (s32 i = 0; i < rf->qn + 4; i++) {
        s64 c, beat, bt;
        u32 bid;
        u8 bslot;
        if (i < rf->qn) {
            const RfPlan *p = &rf->q[(rf->qh + i) % RF_QUEUE];
            if (p->idle) continue;
            c = p->contact, beat = p->beat, bid = rf_blob_sound(rf, p, &bt, &bslot);
        } else {
            const u32 k = (u32)(i - rf->qn);
            if (k >= rf->nex || k >= 4) continue;
            const RfExchange *x = &rf->ex[rf->nex - 1 - k];
            if (x->idle) continue;
            c = (s64)x->beat - x->lead, beat = x->beat, bid = x->blob_sfx, bt = c + x->blob_dt, bslot = x->blob_slot;
        }
        const s64 d = (s64)tick - c;
        if (d < -RF_BLOB_FAR || d > RF_BLOB_POST || st->done == (u64)c + 1u) continue;
        if (bid && (s64)tick == bt && (sfx == bid || slot == bslot)) {
            st->done = (u64)c + 1u;
            if (target) *target = (u64)beat;
            return sfx == bid ? 1 : 2;
        }
        const bool late = (bid ? (s64)tick > bt : true) && d >= -RF_BLOB_PRE;
        if (late && (d < 0 ? -d : d) < best) best = d < 0 ? -d : d, fc = c, fbeat = beat;
    }
    if (fc < 0) return 0;
    st->done = (u64)fc + 1u;
    if (target) *target = (u64)fbeat;
    return 2;
}

void rhythmfight_set_align(RhythmFight *rf, bool align, bool snap)
{
    co_join(rf);
    if (rf) rf->cfg.align_peaks = align, rf->cfg.snap_peaks = align && snap;
}

void rhythmfight_set_sound(RhythmFight *rf, u32 id, f32 lead_ms, f32 amp)
{
    co_join(rf);
    for (u32 k = 0; k < rf->nsnd; k++)
        if (rf->snd[k].id == id) {
            rf->snd[k].lead_ms = lead_ms, rf->snd[k].amp = amp;
            return;
        }
    if (rf->nsnd < sizeof rf->snd / sizeof rf->snd[0]) rf->snd[rf->nsnd].id = id, rf->snd[rf->nsnd].lead_ms = lead_ms, rf->snd[rf->nsnd].amp = amp, rf->nsnd++;
}

void rhythmfight_note_peak(RhythmFight *rf, u32 contact_tick, f32 peak_ms, u32 sfx)
{
    co_join(rf);
    for (u32 i = rf->nex; i-- > 0;)
        if (rf->ex[i].beat == contact_tick) {
            if (isnan(rf->ex[i].peak_ms)) rf->ex[i].peak_ms = peak_ms, rf->ex[i].sfx = sfx;
            return;
        }
}

// --- stats, report, overlay ----------------------------------------------------------------------------------------------------

static void tally(const RhythmFight *rf, RfStats *s)
{
    *s = rf->st;
    s->exchanges = s->exact = s->on1 = s->fallbacks = s->missed = s->plan_miss = s->on_plan = s->aligned = s->align_failed = s->idle = s->teleports = 0;
    memset(s->by_kind, 0, sizeof s->by_kind);
    memset(s->seen_ok, 0, sizeof s->seen_ok);
    memset(s->bars, 0, sizeof s->bars);
    memset(s->by_mov, 0, sizeof s->by_mov);
    s->beats = s->beats_hit = 0;
    s->gap_sum = s->travel_sum = 0.0;
    s->travel_max = 0.0F;
    s->launches = s->lost_launch = s->lost_other = s->chased = s->aerials = s->air_contacts = 0;
    s64 b0 = -1, b1 = -1;
    u8 hit[4096], launch[4096];   // by beat index: a contact on its planned tick; ... that launched a fighter
    memset(hit, 0, sizeof hit);
    memset(launch, 0, sizeof launch);
    for (u32 i = 0; i < rf->nex; i++) {
        const RfExchange *x = &rf->ex[i];
        const bool done = x->offset != RF_NO_CONTACT || (s64)x->beat + 20 < rf->last_T || i + 1 < rf->nex;
        if (!done) continue;
        s->teleports += x->teleport;
        const s64 bi = beat_index_of(rf, x->beat);
        if (b0 < 0) b0 = bi;
        b1 = bi;
        if (x->idle) {
            s->idle++;
            continue;
        }
        s->exchanges++;
        s->by_kind[x->kind]++;
        s->by_mov[x->mov_a < MV_COUNT ? x->mov_a : 0]++;
        s->gap_sum += x->gap0, s->travel_sum += x->travel_a;
        if (x->travel_a > s->travel_max) s->travel_max = x->travel_a;
        if (x->offset == 0) s->exact++;
        if (x->offset != RF_NO_CONTACT && abs(x->offset) <= 1) s->on1++;
        if (x->offset != -x->lead) s->plan_miss++;
        else s->on_plan++;
        const bool shown = x->seen == x->kind && x->offset == -x->lead;
        if (shown) s->seen_ok[x->kind]++;
        if (x->offset != RF_NO_CONTACT && x->offset == -x->lead && bi >= 0 && bi < (s64)sizeof hit) hit[bi] = 1, launch[bi] = x->launch;
        s->launches += x->launch, s->aerials += x->aerial, s->air_contacts += x->air;
        s->aligned += x->lead > 0;
        s->align_failed += x->align_failed;
        s->fallbacks += x->fallback;
        s->missed += x->missed;
    }
    if (rf->cfg.list) {   // the targets passed, and those with a contact on their planned tick
        s->due = s->landed = 0;
        for (u32 i = 0; i < rf->ntg; i++) s->due += (s64)rf->tg[i] < rf->last_T;
        for (u32 i = 0; i < rf->nex; i++) {
            const RfExchange *x = &rf->ex[i];
            if (!x->idle && x->offset != RF_NO_CONTACT && x->offset == -x->lead && (s64)x->beat < rf->last_T) s->landed++;
        }
        s->targets_missed = s->due > s->landed ? s->due - s->landed : 0;
    }
    s->blows = rf->nbl, s->blows_won = s->blows_tied = s->blows_due = s->blows_landed = 0;
    for (u32 k = 0; k < rf->nbl; k++) {
        s->blows_won += rf->bl[k].winner >= 0, s->blows_tied += rf->bl[k].winner == -1;
        if (rf->bl[k].winner < 0 || (s64)rf->bl[k].B >= rf->last_T) continue;
        s->blows_due++;
        for (u32 i = 0; i < rf->nex; i++) {
            const RfExchange *x = &rf->ex[i];
            if (x->blow == k + 1 && !x->idle && x->attacker == (u8)rf->bl[k].winner && x->seen == RFK_HIT && x->offset == -x->lead) s->blows_landed++;
        }
    }
    s->beats_spanned = b0 >= 0 ? (u64)(b1 - b0) : 0;
    if (b0 >= 0) {   // the beats from the first exchange's to the last one's, and the whole bars among them
        s32 last = -1;   // the last contact's beat: an empty beat after it is lost to a launch when that contact launched someone
        for (s64 n = b0; n <= b1 && n < (s64)sizeof hit; n++) {
            s->beats++, s->beats_hit += hit[n];
            if (hit[n]) {
                if (last >= 0 && launch[last] && last == n - 1) s->chased++;
                last = (s32)n;
            } else if (last >= 0) {
                if (launch[last]) s->lost_launch++;
                else s->lost_other++;
            }
        }
        for (s64 bar = (b0 + 3) / 4; bar * 4 + 3 <= b1 && bar * 4 + 3 < (s64)sizeof hit; bar++) {
            s32 c = 0;
            for (s32 k = 0; k < 4; k++) c += hit[bar * 4 + k];
            s->bars[c]++;
        }
    }
}

const RfStats *rhythmfight_stats(const RhythmFight *rf)
{
    co_join(rf);
    static RfStats s;
    tally(rf, &s);
    return &s;
}

const RfExchange *rhythmfight_exchanges(const RhythmFight *rf, u32 *n)
{
    co_join(rf);
    if (n) *n = rf->nex;
    return rf->ex;
}

const char *rhythmfight_kind_name(s32 k) { return k >= 0 && k <= RFK_COUNT ? kKindName[k] : "?"; }
const char *rhythmfight_move_name(s32 m) { return m >= 0 && m < M_COUNT ? kMoveName[m] : "-"; }
const char *rhythmfight_movement_name(s32 m) { return m >= 0 && m < MV_COUNT ? kMovName[m] : "-"; }
bool rhythmfight_running(const RhythmFight *rf) { return rf->started; }
bool rhythmfight_repositioned(const RhythmFight *rf) { return rf->repositioned; }

void rhythmfight_report(const RhythmFight *rf, FILE *f, bool log)
{
    co_join(rf);
    RfStats s;
    tally(rf, &s);
    const f64 ms_tick = 1000.0 / 60.0;
    if (rf->cfg.list)
        fprintf(f, "rhythm-fight: chart targets: %u notes merged into %u targets (%u merged, gap %d ticks); %u due: %u landed on their tick, %u missed\n", (unsigned)s.notes,
                (unsigned)s.targets, (unsigned)s.merged, (int)s.merge_gap, (unsigned)s.due, (unsigned)s.landed, (unsigned)s.targets_missed);
    fprintf(f, "rhythm-fight: %g BPM (%.3f ticks a beat), every %d, pack %s%s%s, rules 0x%x, %llu ticks\n", (double)rf->cfg.bpm, rf->tpb, (int)(rf->cfg.every > 0 ? rf->cfg.every : 1),
            rf->cfg.pack_params ? "params" : "", rf->cfg.pack_params && rf->cfg.pack_turbo ? "+" : "", rf->cfg.pack_turbo ? "turbo" : (rf->cfg.pack_params ? "" : "off"),
            (unsigned)rf->cfg.rules, (unsigned long long)s.ticks);
    fprintf(f, "  beats with a contact %u of %u (%.0f%%); whole bars by contacts 4/4 %u, 3/4 %u, 2/4 %u, 1/4 %u, 0/4 %u\n", (unsigned)s.beats_hit, (unsigned)s.beats,
            s.beats ? 100.0 * s.beats_hit / s.beats : 0.0, (unsigned)s.bars[4], (unsigned)s.bars[3], (unsigned)s.bars[2], (unsigned)s.bars[1], (unsigned)s.bars[0]);
    fprintf(f, "  exchanges %u: on the beat tick %u (%.0f%%), within +-1 %u; %.2f beats an exchange; fallbacks to a hit %u, beats missed %u, idle beats %u\n", (unsigned)s.exchanges,
            (unsigned)s.exact, s.exchanges ? 100.0 * s.exact / s.exchanges : 0.0, (unsigned)s.on1, s.exchanges > 1 ? (double)s.beats_spanned / (s.exchanges - 1) : 0.0,
            (unsigned)s.fallbacks, (unsigned)s.missed, (unsigned)s.idle);
    if (rf->cfg.align_peaks)
        fprintf(f, "  peak alignment: %u exchanges moved before the beat by their hit sound's lead, %u couldn't be; %u contacts on their planned tick\n", (unsigned)s.aligned,
                (unsigned)s.align_failed, (unsigned)s.on_plan);
    fprintf(f, "  by kind (planned: shown on the planned tick):");
    for (s32 k = 0; k < RFK_COUNT; k++) fprintf(f, " %s %u:%u", kKindName[k], (unsigned)s.by_kind[k], (unsigned)s.seen_ok[k]);
    fprintf(f, "\n  launches %u: beats lost after a launch %u, after another contact %u; the next beat's contact right after a launch %u; aerial exchanges %u (%.0f%%), a fighter airborne at the contact %u",
            (unsigned)s.launches, (unsigned)s.lost_launch, (unsigned)s.lost_other, (unsigned)s.chased, (unsigned)s.aerials, s.exchanges ? 100.0 * s.aerials / s.exchanges : 0.0, (unsigned)s.air_contacts);
    fprintf(f, "\n  the attacker's movement:");
    for (s32 m = 0; m < MV_COUNT; m++) fprintf(f, " %s %u", kMovName[m], (unsigned)s.by_mov[m]);
    fprintf(f, "; distance at the exchange's start %.1f on average, the attacker moved %.1f by the contact (largest %.1f)\n", s.exchanges ? s.gap_sum / s.exchanges : 0.0,
            s.exchanges ? s.travel_sum / s.exchanges : 0.0, (double)s.travel_max);
    if (rf->filler)
        fprintf(f, "  filler: %u segments of neutral play (%u fell back to both standing); exchanges with filler in their wait %u, kept plain %u\n", (unsigned)s.fill_segments,
                (unsigned)s.fill_plain, (unsigned)s.deco_ok, (unsigned)s.deco_plain);
    fprintf(f, "  plan misses %u, checksum misses %u, late plans %u, percent resets %u, teleports (last-resort resets) %u, act-out / turbo cancels %u\n", (unsigned)s.plan_miss,
            (unsigned)s.checksum_miss, (unsigned)s.late_plans, (unsigned)s.percent_resets, (unsigned)s.repositions, (unsigned)s.cancels);
    fprintf(f, "  planning: %u plans, %u rollouts, %llu rollout ticks (%.0f a plan); %.2f ms a tick on average, longest step %.1f ms\n", (unsigned)s.plans, (unsigned)s.rollouts,
            (unsigned long long)s.rollout_ticks, s.plans ? (double)s.rollout_ticks / s.plans : 0.0, s.ticks ? s.plan_ms_total / s.ticks : 0.0, s.plan_ms_max);
    if (s.capped) fprintf(f, "  plans whose search reached the game's cap (RfGameOps.job_cap): %u\n", (unsigned)s.capped);
    fprintf(f, "  rollout checkpoints: %llu of the rollout ticks skipped (%.0f%%), %u states loaded, %u saved\n", (unsigned long long)s.ck_skipped,
            s.rollout_ticks ? 100.0 * (double)s.ck_skipped / (double)s.rollout_ticks : 0.0, (unsigned)s.ck_loads, (unsigned)s.ck_saves);
    if (s.idle_ms > 0.0) fprintf(f, "  planning while the display waited (rhythmfight_idle_begin): %.0f ms\n", s.idle_ms);
    fprintf(f, "  planner wall time: longest step %.1f ms (match tick %llu), steps over 16.7 ms %u, over 20 ms %u, over 33 ms %u; the start's measuring %.1f ms, longest plan finished at once %.1f ms\n",
            s.step_ms_max, (unsigned long long)s.step_max_tick, (unsigned)s.steps_over_frame, (unsigned)s.steps_over_20, (unsigned)s.steps_over_33, s.start_ms, s.late_ms_max);
    u32 npk = 0;
    f64 pk_sum = 0.0, pk_max = 0.0;
    for (u32 i = 0; i < rf->nex; i++)
        if (!isnan(rf->ex[i].peak_ms)) npk++, pk_sum += rf->ex[i].peak_ms, pk_max = fabs(rf->ex[i].peak_ms) > pk_max ? fabs(rf->ex[i].peak_ms) : pk_max;
    if (npk) fprintf(f, "  hit sound peaks vs the beat's click: %u measured, mean %+.1f ms, largest |offset| %.1f ms\n", (unsigned)npk, pk_sum / npk, pk_max);
    if (!log) return;
    fprintf(f, "  #    beat   contact  off(F)  off(ms)  planned     seen        attacker  moves                    approach   gap  moved  peak vs click (ms)\n");
    for (u32 i = 0; i < rf->nex; i++) {
        const RfExchange *x = &rf->ex[i];
        char mv[40], pk[24];
        if (x->idle) {
            fprintf(f, "  %-4u %-6u (idle: no contact)%s\n", (unsigned)i, (unsigned)x->beat, x->teleport ? "  (teleport)" : "");
            continue;
        }
        snprintf(mv, sizeof mv, "%s%s%s", kMoveName[x->move_a], x->move_d != RF_NO_MOVE ? " / " : "", x->move_d != RF_NO_MOVE ? kMoveName[x->move_d] : "");
        if (isnan(x->peak_ms)) snprintf(pk, sizeof pk, "-");
        else snprintf(pk, sizeof pk, "%+.1f (sfx %u)", (double)x->peak_ms, (unsigned)x->sfx);
        char off[12], offms[12], ct[12];
        if (x->offset == RF_NO_CONTACT) snprintf(off, sizeof off, "-"), snprintf(offms, sizeof offms, "-"), snprintf(ct, sizeof ct, "-");
        else snprintf(off, sizeof off, "%+d", (int)x->offset), snprintf(offms, sizeof offms, "%+.1f", x->offset * ms_tick), snprintf(ct, sizeof ct, "%u", (unsigned)x->contact);
        fprintf(f, "  %-4u %-6u %-8s %-7s %-8s %-11s %-11s P%u        %-24s %-9s %5.1f %5.1f  %s%s%s%s\n", (unsigned)i, (unsigned)x->beat, ct, off, offms, kKindName[x->kind],
                kKindName[x->seen], (unsigned)x->attacker + 1, mv, x->mov_a < MV_COUNT ? kMovName[x->mov_a] : "-", (double)x->gap0, (double)x->travel_a, pk,
                x->fallback ? "  (fallback)" : "", x->missed ? "  (missed beat)" : "", x->teleport ? "  (teleport)" : "");
    }
}

void rhythmfight_overlay(const RhythmFight *rf, u64 tick, UiDrawList *dl)
{
    co_join(rf);
    if (rf->cfg.list) {   // (chart targets: no bars, the counts)
        RfStats s;
        tally(rf, &s);
        char buf[160];
        snprintf(buf, sizeof buf, "TARGETS %u  MERGED %u  LANDED %u  MISSED %u", (unsigned)s.targets, (unsigned)s.merged, (unsigned)s.landed, (unsigned)s.targets_missed);
        uidl_text(dl, 160.0F - uidl_text_w(buf, 3.0F) * 0.5F, 4.0F, 3.0F, ui_rgba(200, 205, 225, 255), buf);
        return;
    }
    const f64 bpos = (f64)tick / rf->tpb;
    const s64 n = (s64)floor(bpos);
    const s64 since = (s64)tick - rf_beat_tick(rf, n);
    const s32 in_bar = (s32)(n & 3);
    const f32 pulse = since < 12 ? 1.0F - (f32)since / 12.0F : 0.0F;
    const f32 bw = 12.0F, bh = 4.0F, gap = 2.0F, x0 = 160.0F - (4.0F * bw + 3.0F * gap) * 0.5F, y0 = 4.0F;
    for (s32 i = 0; i < 4; i++) {
        const bool on = i == in_bar;
        const u8 base = on ? (u8)(120 + 135.0F * pulse) : 40;
        const u32 col = i == 0 ? ui_rgba(base, (u8)(base * 0.8F), 60, 255) : ui_rgba((u8)(base * 0.8F), (u8)(base * 0.9F), base, 255);
        uidl_rect(dl, x0 + (f32)i * (bw + gap), y0, bw, bh, col);
    }
    char buf[200];
    snprintf(buf, sizeof buf, "RHYTHM FIGHT  %g BPM%s%s", (double)rf->cfg.bpm, rf->cfg.pack_params ? "  PACK" : "", rf->cfg.pack_turbo ? "  TURBO" : "");
    uidl_text(dl, 160.0F - uidl_text_w(buf, 3.0F) * 0.5F, y0 + bh + 2.0F, 3.0F, ui_rgba(200, 205, 225, 255), buf);
    const RfExchange *last = NULL;
    for (u32 i = rf->nex; i-- > 0;)
        if (!rf->ex[i].idle && (rf->ex[i].offset != RF_NO_CONTACT || rf->ex[i].seen != RFK_COUNT)) {
            last = &rf->ex[i];
            break;
        }
    if (last && (s64)tick - (s64)last->beat < 60) {
        char mv[48];
        snprintf(mv, sizeof mv, "%s%s%s", kMoveName[last->move_a], last->move_d != RF_NO_MOVE ? " / " : "", last->move_d != RF_NO_MOVE ? kMoveName[last->move_d] : "");
        for (char *c = mv; *c; c++) *c = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        char kn[24];
        snprintf(kn, sizeof kn, "%s", kKindName[last->seen]);
        for (char *c = kn; *c; c++) *c = (char)(*c >= 'a' && *c <= 'z' ? *c - 32 : *c);
        snprintf(buf, sizeof buf, "P%u %s  %+dF  %s", (unsigned)last->attacker + 1, kn, last->offset == RF_NO_CONTACT ? 0 : (int)last->offset, mv);
        const bool ok = last->offset == -last->lead && last->seen == last->kind;
        uidl_text(dl, 160.0F - uidl_text_w(buf, 3.6F) * 0.5F, y0 + bh + 6.5F, 3.6F, ok ? ui_rgba(120, 255, 150, 255) : ui_rgba(255, 190, 90, 255), buf);
    }
    RfStats s;
    tally(rf, &s);
    snprintf(buf, sizeof buf, "BEATS HIT %u/%u", (unsigned)s.beats_hit, (unsigned)s.beats);
    uidl_text(dl, 160.0F - uidl_text_w(buf, 2.6F) * 0.5F, y0 + bh + 11.5F, 2.6F, ui_rgba(170, 180, 205, 255), buf);
}

// --- create / destroy -------------------------------------------------------------------------------------------------------

RhythmFight *rhythmfight_create(const RfConfig *cfg)
{
    RhythmFight *rf = calloc(1, sizeof *rf);
    if (!rf) return NULL;
    rf->cfg = *cfg;
    if (rf->cfg.bpm < 40.0F) rf->cfg.bpm = 40.0F;
    if (rf->cfg.bpm > 300.0F) rf->cfg.bpm = 300.0F;
    if (!(rf->cfg.kinds & RFK_ALL)) rf->cfg.kinds = RFK_ALL;
    rf->cfg.kinds &= RFK_ALL;
    if (rf->cfg.budget <= 0) rf->cfg.budget = 400;
    if (!(rf->cfg.budget_ms > 0.0F)) rf->cfg.budget_ms = RF_BUDGET_MS;
    if (!(rf->cfg.budget_max_ms > 0.0F)) rf->cfg.budget_max_ms = RF_BUDGET_MAX_MS;
    if (rf->cfg.budget_max_ms < rf->cfg.budget_ms) rf->cfg.budget_max_ms = rf->cfg.budget_ms;
    if (rf->cfg.every < 0) rf->cfg.every = 0;
    if (rf->cfg.rules == 0) rf->cfg.rules = RFR_ALL;
    if (rf->cfg.rules == RFR_NONE) rf->cfg.rules = 0;
    if (rf->cfg.heal_pct <= 0.0F) rf->cfg.heal_pct = RF_HEAL_DEFAULT;
    if (rf->cfg.air == 0) rf->cfg.air = RFA_ALL;
    if (rf->cfg.air == RFA_NONE) rf->cfg.air = 0;
    if (rf->cfg.air_jumps <= 0) rf->cfg.air_jumps = RF_AIR_JUMPS;
    if (rf->cfg.air_speed <= 0.0F) rf->cfg.air_speed = RF_AIR_SPEED;
    if (rf->cfg.air_friction <= 0.0F) rf->cfg.air_friction = RF_AIR_FRICTION;
    if (rf->cfg.kb <= 0.0F) rf->cfg.kb = RF_KB;
    if (rf->cfg.aerial_bias == 0.0F) rf->cfg.aerial_bias = RF_AERIAL_BIAS;
    if (rf->cfg.aerial_bias < 0.0F) rf->cfg.aerial_bias = 0.0F;
    rf->tpb = 3600.0 / (f64)rf->cfg.bpm;
    rf->span = rf->cfg.list ? RF_SPAN_DEFAULT : rf->tpb;
    rf->rng = cfg->seed * 2654435761u + 977u;
    rf->scratch = malloc(sizeof(Sim));
    rf->ex = malloc(sizeof(RfExchange) * RF_LOG_MAX);
    rf->q = malloc(sizeof(RfPlan) * RF_QUEUE);
    rf->cur_ex = -1;
    rf->last_beat_idx = -1;
    rf->rest_beat = -1;
    rf->idle_T = -1000;
    rf->joblog = getenv("RF_JOBLOG") != NULL;
    rf->filler = cfg->filler > 0 || (cfg->filler == 0 && cfg->list);
    rf->frng = cfg->seed * 747796405u + 2891336453u;
    rf->g = &rf_game_melee, rf->k = 1.0F, rf->sk = 1.0F;   // (until the match's fighters bind theirs: bind_game)
    rf->turbo_mark = rf_cancels(rf);
    if (!rf->scratch || !rf->ex || !rf->q) {
        rhythmfight_destroy(rf);
        return NULL;
    }
    memset(rf->scratch, 0, sizeof(Sim));
    return rf;
}

void rhythmfight_destroy(RhythmFight *rf)
{
    if (!rf) return;
    co_stop(rf);
    free(rf->scratch);
    free(rf->base);
    free(rf->nbase);
    free(rf->base0);
    ck_free(rf->ck);
    free(rf->ex);
    free(rf->q);
    free(rf->tg);
    free(rf);
}

// --- chart targets ------------------------------------------------------------------------------------------------------------

u32 rhythmfight_merge_targets(const u32 *notes, u32 n, s32 min_gap, u32 *out, u32 *absorbed)
{
    if (min_gap < 1) min_gap = 1;
    u32 nt = 0;
    for (u32 i = 0; i < n;) {
        const u32 at = notes[i];   // (read before the write: out may be notes)
        u32 k = i + 1;
        while (k < n && notes[k] < at + (u32)min_gap) k++;
        if (absorbed) absorbed[nt] = k - i - 1;
        out[nt++] = at;
        i = k;
    }
    return nt;
}

static int cmp_u32(const void *a, const void *b)
{
    const u32 x = *(const u32 *)a, y = *(const u32 *)b;
    return x < y ? -1 : x > y;
}

void rhythmfight_set_targets(RhythmFight *rf, const u32 *ticks, u32 n, s32 min_gap)
{
    if (!rf) return;
    co_drop(rf);   // (a job under way is dropped: planning starts over from the live state)
    chain_rewind(rf);
    if (min_gap <= 0) min_gap = RF_MERGE_GAP;
    if (min_gap > RF_MERGE_GAP_MAX) min_gap = RF_MERGE_GAP_MAX;
    u32 *t = n ? malloc(sizeof *t * n) : NULL;
    if (n && !t) n = 0;
    if (n) memcpy(t, ticks, sizeof *t * n), qsort(t, n, sizeof *t, cmp_u32);
    const u32 nt = n ? rhythmfight_merge_targets(t, n, min_gap, t, NULL) : 0;
    free(rf->tg);
    rf->tg = t, rf->ntg = nt;
    rf->cfg.list = true;
    // the log and the stats start over (the measured tables, the sound leads and the live match stay)
    const f64 start_ms = rf->st.start_ms;
    memset(&rf->st, 0, sizeof rf->st);
    rf->st.start_ms = start_ms;
    rf->st.notes = n, rf->st.targets = nt, rf->st.merged = n - nt, rf->st.merge_gap = min_gap;
    rf->nex = 0, rf->cur_ex = -1;
    rf->last_beat_idx = -1, rf->idle_beats = 0, rf->rest_beat = -1;
    rf->nbl = 0;   // (new targets: the blows, if any, are given again after them)
    if (rf->cfg.filler == 0) rf->filler = true;   // (list mode now: its default)
    rf->qn = rf->qn > 0 && rf->playing ? 1 : 0;   // (the playing plan plays on: requeue)
    rf->job.active = false;
    rf->relist = rf->started;   // (not started yet: the start plans from the live state anyway)
}

// --- critical blows --------------------------------------------------------------------------------------------------------------

void rhythmfight_set_blows(RhythmFight *rf, const RfBlow *b, u32 n)
{
    if (!rf) return;
    co_drop(rf);
    chain_rewind(rf);
    if (n > RF_BLOWS) n = RF_BLOWS;
    rf->nbl = 0;
    u32 dropped = 0;
    for (u32 k = 0; k < n; k++) {
        const u32 B = b[k].blow;
        if (B <= b[k].finalize) continue;
        // the targets in the blow's approach and the loser's flight go; the blow joins the list (in order)
        u32 m = 0;
        for (u32 i = 0; i < rf->ntg; i++) {
            const u32 t = rf->tg[i];
            if (t + RF_BLOW_NEED > B && t < B + RF_BLOW_CLEAR) {
                dropped++;
                continue;
            }
            rf->tg[m++] = t;
        }
        u32 *g = realloc(rf->tg, sizeof *g * (m + 1));
        if (!g) continue;
        rf->tg = g;
        u32 at = m;
        while (at > 0 && g[at - 1] > B) at--;
        memmove(&g[at + 1], &g[at], sizeof *g * (m - at));
        g[at] = B;
        rf->ntg = m + 1;
        rf->bl[rf->nbl].F = b[k].finalize, rf->bl[rf->nbl].B = B, rf->bl[rf->nbl].ko = b[k].ko;
        rf->bl[rf->nbl].winner = -2, rf->bl[rf->nbl].known_T = 0;
        rf->nbl++;
    }
    rf->st.blow_dropped = dropped;
    rf->st.targets = rf->ntg;
    memset(rf->st.blow_move, RF_NO_MOVE, sizeof rf->st.blow_move);
    rf->qn = rf->qn > 0 && rf->playing ? 1 : 0;   // (the playing plan plays on: requeue)
    rf->job.active = false;
    rf->relist = rf->started;
}

void rhythmfight_blow_winner(RhythmFight *rf, u32 i, s32 winner)
{
    co_join(rf);
    if (!rf || i >= rf->nbl || rf->bl[i].winner != -2) return;
    rf->bl[i].winner = (s8)(winner == 0 || winner == 1 ? winner : -1);
    rf->bl[i].known_T = rf->last_T;
}

// --- the game -----------------------------------------------------------------------------------------------------------------------

const RfGameOps *rhythmfight_game(const RhythmFight *rf) { return rf && rf->g ? rf->g : &rf_game_melee; }

bool rhythmfight_sfx(const RhythmFight *rf, u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags)
{
    return rhythmfight_game(rf)->sfx(kind, args, nargs, id, flags);
}
