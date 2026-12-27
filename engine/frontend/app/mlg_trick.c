// mlg_trick.c — the MLG final blow's staged sequence, FALL to NOSCOPE (song 33.75 to 50.00 s; ui/mlgcine.h), one continuous scene
// (research/ui/mlg_theme.md "The trickshot"). Registered for the five shots with one module so nothing is released between them.
//
// It is fake. The fighters are the match's own characters in a small Sim of their own (the match's assets, so the same stage and
// costumes) that is never the session's: every victim hangs in the air at a scripted place, its own fall clip playing (a real
// fighter code step each tick, its position then overwritten), and the winner runs, jumps and double jumps by pad input through its
// game's real code, so each game's own run / jump / double jump clips play. The stage is its silhouette over the theme's background.
//
// Everything is a pure function of the cinematic's time: the actor Sim is stepped from its start to the tick the time asks for
// (slow motion in FALL: a tenth of a step a tick; from RUNUP on one step a tick) and the draw interpolates between the two
// worlds. A seek or a rollback restores the start and steps again; the session's World is never touched. No rand, no clock.
//
// Shots (all times are the song's seconds; the stills' grade, mlg_stills_grade, carries on through all of them to the shot):
//   FALL     33.75  the victims falling in slow motion, three camera angles cut on the song's accents (low and close looking up, from above, the face)
//   RUN      36.54  full speed: the winner running straight at the viewer, close, from the front; the camera backs away at the runner's speed, tracking
//                   one number (the run's distance along its line), never a bone
//   RUNUP    39.00  a stationary camera low at the ledge's corner: the winner runs in and takes ONE pronounced jump; a screen shake and dust at the
//                   take-off, then time slows so the fighter is still rising when the shot cuts
//   SPIN     40.50  the winner's double jump from straight behind; the camera orbits it faster and faster while closing in, to its eyes (no stage)
//   POV      42.00  the winner's own view down a scope, turning, slowing; the victims cross the scope once a turn, larger each time
//   NOSCOPE  44.95  the shot: the hit marker and the flash on that frame, the scope gone in 0.15 s, the explosion bursting by 0.1 s, the cut back to the winner
// ref: research/ui/mlg_theme.md; the owner's spec (the seventh scene).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "fsession.h"
#include "gameend.h"
#include "mesh.h"
#include "mlgdirector.h"
#include "audio.h"
#include "backdrop_mlg.h"
#include "models.h"
#include "mlg_stills.h"
#include "postfx.h"
#include "rmodel.h"
#include "sm_sim.h"
#include "sm_split.h"
#include "stagemod.h"
#include "themebd.h"
#include "themeview.h"
#include "tri2d.h"

// ---- the look (the tunables) ----
#define SLOW 0.18F                 // FALL: steps a display tick (slow motion: the clip advances a good way over its seconds)
#define PREROLL 36                 // steps the victims fall before the shot's first (their clip is under way)
#define WARM 40                    // steps the winner has run before RUNUP's first (the dry run's, in place; the real one's are RUN's)
#define N_PRESS 14                 // RUNUP: the dry run's first guess at the steps of running from its first to the jump's press; the second pass moves the press
                                   // so the take-off (the first state in the air) lands on the player's beat 8 (Trick.n_press)
#define N_PRESS_MAX 64
#define X_HOLD 6                   // steps the jump button is held (the full hop)
#define RISE_USED 0.60F            // of the first jump's rise the shot's last tick has reached (a fraction: the fighter never reaches the top)
#define SLOW_MAX 0.55F             // the most of the shot's remaining real time the slowed rise may spend (it is always slower than real time)
#define FALL_DROP 0.9F             // the victims' descent through FALL, in victim heights
#define HOLD_SPAN 0.4F             // the winner hangs after its double jump's apex (not simulated further)
#define FALL_FOV 32.0F
#define RUN_FOV 28.0F
#define SPIN_FOV 50.0F
#define SPIN_HOLD 0.13F            // seconds the spin starts square behind the winner before it turns
#define POV_FOV 24.0F
#define POV_NEAR 5.0F              // the victims' distance from the winner at the shot, in victim heights
#define SPIN_CLOSE 0.9F           // the share of SPIN + POV-lead the camera takes to reach the eyes
#define NS_BLAST_AT ((f32)MLG_BLAST_TICKS / 60.0F)   // seconds after the shot the blast starts (the sound's tick is the same constant: app/audio.c)
#define NS_SCOPE_GONE 0.15F        // the scope is dropped and gone this long after the shot
#define NS_CUT_BACK 9.0F           // the cut back to the winner: never now (MLG_REPLAY cuts in 0.70 s after the shot, ui/mlgcine.h); kept for its looks
#define ZOOM_AT 40.50F             // song seconds: the zoom to the winner's eyes and the scope's coming into focus keep the clock they had when SPIN started here
                                   // (SPIN starts on beat 9 now, 39.70 s: it holds the orbit's radius until then)
#define SPIN_EXIT_TAU 0.06F        // the turn after the shot (beat 18): still fast at the drop, it runs out over about this long
#define HFIX 1.5F                  // a body box (the hurtboxes' extent) to the fighter's drawn height
#define PI_F 3.14159265F
#define MAXV 3
// FALL's cuts (song seconds): the player's beats 2 and 3 (34.76, 35.47 s); FALL itself starts on beat 1. RUN's angles: beats 5 and 6.
// (each on the tick nearest its beat, as the shots' starts are: the cut's first frame is that tick's)
static f32 beat_cut(s32 i) { return MLG_SONG_AT + floorf((mlgcine_beat(i) - MLG_SONG_AT) * 60.0F + 0.5F) / 60.0F - 1e-4F; }   // (a hair early: the tick itself is past it)
#define FALL_CUT_1 beat_cut(2)
#define FALL_CUT_2 beat_cut(3)
#define RUN_CUT_1 beat_cut(5)
#define RUN_CUT_2 beat_cut(6)

// song seconds of the shots' starts (mlgcine.h's ticks)
static f32 t_of(MlgShot s) { return MLG_SONG_AT + (f32)mlgcine_start(s) / 60.0F; }
// (RUN's cut, the stills' cuts and FALL's own angles' cuts are shot starts: the grade's flash and the chromatic split come on each)

typedef struct Trick {
    Sim *sim, *prev, *init;      // the actor world as of step k (k+1 after the first), the one before it, its start
    u32 match;
    bool ok, bad;
    s32 k;                       // the step the sim is at (steps taken since the start)
    s32 ent_w, ent_v[MAXV], nv;  // entity indices (winner, victims)
    s32 ent_x[8], nx;            // partners and other bodies (stood by the victims)
    s32 port_w;
    s32 n_press;                 // RUNUP: the steps from its first to the jump's press (the take-off on beat 8: the dry run's second pass)
    // the geometry
    f32 xl, yf, xr;              // the main floor's left end and top, and its right end
    f32 hv, hw;                  // victim and winner heights
    f32 x_jump, x_start;         // where the winner jumps from, and where its run starts (RUN holds it in place there, running; RUNUP lets it go)
    f32 run_cy, run_h;           // the run pose's body box, a mean over the dry run's run: its middle above the feet and its height (the framing's numbers: measured once, not tracked)
    f32 v_run;                   // the run's speed (units a step: the dry run's mean: the number RUN's camera follows)
    s32 k_ru0;                   // the actor's step at which RUNUP begins (the winner stops being held in place)
    s32 n_dj;                    // the step (since k_ru0) the double jump is pressed: where the shot's slow rise has got to (it belongs to SPIN)
    s32 m_to;                    // the take-off's state (steps since k_ru0): the first one in the air
    f32 s_cut;                   // the state at the cut (since k_ru0); the slow rise: after the take-off the first jump's height follows ru_H1 (1 - e^(-w / RU_TAU)) + ru_vf w by real tick w
    f32 ru_V, ru_H1, ru_vf;      // RUNUP's frame height (world units, from the fighter's drawn box), the pop's height, the final constant rise (units a tick)
    f32 ytab[190];               // the dry run's first jump: the height gained at state m_to - 1 + j (j = 0..yn)
    s32 yn;
    f32 x_to, y_floor, rise_cut, k_shot;  // the take-off's place, the height gained by the cut, the actor's step at the shot
    f32 x_v, y_v0, y_v1;         // the victims' x, and their heights at the start and at the shot
    f32 dxh, dyh;                // the hold's offset from the jump point and floor (the dry run)
    s32 k_hold;                  // the step (since the run) the winner's hold begins
    f32 x_h, y_h;                // the hold's place
    f32 trav;                    // how far the winner drifts left after its hold
    bool holding;
    f32 yc_prev;
    // the dry run's results
    bool dry;
} Trick;
static Trick G;

static f32 clamp01(f32 x) { return x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x; }
static f32 smooth(f32 x) { x = clamp01(x); return x * x * (3.0F - 2.0F * x); }
static f32 lerpf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }
static Vec3 vadd(Vec3 a, Vec3 b) { return (Vec3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 vsub(Vec3 a, Vec3 b) { return (Vec3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 vmul(Vec3 a, f32 k) { return (Vec3){ a.x * k, a.y * k, a.z * k }; }
static Vec3 vlerp(Vec3 a, Vec3 b, f32 t) { return vadd(a, vmul(vsub(b, a), t)); }
static f32 vlen(Vec3 a) { return sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); }
static Vec3 vnorm(Vec3 a) { const f32 l = vlen(a); return l > 1e-9F ? vmul(a, 1.0F / l) : (Vec3){ 0, 0, -1 }; }
static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
    return x;
}
static f32 rnd(u32 a, u32 b) { return (f32)(hash32(a * 0x9E3779B1U ^ hash32(b + 0x7F4A7C15U)) >> 8) / (f32)(1u << 24); }   // 0..1, a pure function

// ---- the actor ----
static s32 body_box(const World *w, s32 e, Vec3 *c, f32 *h)
{
    f32 hh = 0.0F;
    Vec3 cc = { 0 };
    if (e < 0 || !gameend_body_box(w, e, 1.0F, &cc, &hh)) return 0;
    *c = cc, *h = hh;
    return 1;
}

static void actor_free(void)
{
    free(G.sim), free(G.prev), free(G.init);
    memset(&G, 0, sizeof G);
}

static Entity *ent(Sim *s, s32 i) { return i >= 0 && i < s->world.nentities ? &s->world.entities[i] : NULL; }

// A victim put in the air as the game's own tumble (its damage fly: the motion a fighter plays when it is knocked away), through the game's wake
// the way sim_place_body does it, with a long hitstun and a slow knockback, so the fall plays a real, advancing motion rather than a standing
// pose. False when the game has no wake (the caller puts it plainly).
static bool launch_victim(Sim *s, Entity *e, f32 x, f32 y, s32 facing, f32 kbx, f32 kby)
{
    World *w = &s->world;
    const GameModule *g = e && e->kind == SM_KIND_FIGHTER ? entity_game(w, e) : NULL;
    if (!g || !g->split || !g->split->wake) return false;
    SplitWake wk;
    memset(&wk, 0, sizeof wk);
    wk.pos = (Vec3){ x, y, 0.0F };
    wk.facing = facing < 0 ? -1 : 1;
    wk.floor_line = -1;
    wk.placed = 1;
    wk.percent = e->fighter.percent;
    wk.source = -1;
    wk.carry.kind = SM_SCARRY_DAMAGE;
    wk.carry.tumble = 1;
    wk.carry.frames = 900;
    wk.carry.kb = (Vec2){ kbx, kby };
    const GameId was = sim_view_ent(w, e);
    g->split->wake(w, e, &wk);
    sim_view_as(w, was);
    return true;
}

static void put(Entity *e, Vec3 p)
{
    e->posture.pos = p, e->posture.pos_prev = p;
}

// ---- the time ----
// The actor's step (float: the state between two) at song second T:
//   FALL   slow motion, SLOW steps a tick
//   RUN    one step a tick
//   RUNUP  one step a tick to the take-off, then the first jump's height follows a pop and a slow constant rise (ru_H1, ru_vf), which
//          reaches the frame's planned height at the cut: the fighter is rising still, visibly
//   SPIN.. one step a tick from there
#define RU_V_K 1.7F   // RUNUP's frame height in boxes' heights: hips to feet about 62 % of it
#define RU_TAU 2.5F   // RUNUP's pop: the rise's fast part decays with this time constant (ticks)
// The steps after the take-off state (0 = that state) at which the first jump has gained height h (the dry run's table, interpolated).
static f32 yinv(const Trick *t, f32 h)
{
    for (s32 j = 1; j <= t->yn; j++)
        if (t->ytab[j] >= h) {
            const f32 d = t->ytab[j] - t->ytab[j - 1];
            return (f32)(j - 1) - 1.0F + (d > 1e-6F ? (h - t->ytab[j - 1]) / d : 0.0F);
        }
    return (f32)t->yn - 1.0F;
}

static f32 sim_time_at(const Trick *t, f32 T)
{
    const f32 tF = t_of(MLG_FALL), tRn = t_of(MLG_RUN), tR = t_of(MLG_RUNUP), tS = t_of(MLG_SPIN);
    const f32 s_rn0 = (tRn - tF) * 60.0F * SLOW;
    if (T < tRn) return (T - tF) * 60.0F * SLOW;
    if (T < tR) return s_rn0 + (T - tRn) * 60.0F;
    const f32 u = T - tR, k0 = (f32)t->k_ru0, mt = (f32)t->m_to;
    if (T >= tS) return k0 + t->s_cut + (T - tS) * 60.0F;
    if (u * 60.0F <= mt) return k0 + u * 60.0F;
    const f32 w = u - mt / 60.0F;
    const f32 wt = w * 60.0F;   // real ticks since the take-off
    return k0 + mt + yinv(t, t->ytab[1] + t->ru_H1 * (1.0F - expf(-wt / RU_TAU)) + t->ru_vf * wt);
}

// The actor's step at song second T's time map is sim_time() below; these are functions of steps.
// The victims' place at step k (a pure function): x fixed, y falling, eased from the start's rate; through FALL they also sink (the angles' camera sees them fall).
static f32 victim_y(const Trick *t, f32 k)
{
    const f32 u = clamp01(k / (t->k_shot > 1.0F ? t->k_shot : 1.0F));
    f32 y = lerpf(t->y_v0, t->y_v1, u * (0.35F + 0.65F * u));
    const f32 kf = (t_of(MLG_RUN) - t_of(MLG_FALL)) * 60.0F * SLOW;   // (the steps FALL spans)
    if (k < kf) y -= FALL_DROP * t->hv * k / kf;
    return y;
}

static Vec3 victim_pos(const Trick *t, s32 i, f32 k)
{
    const f32 sp = 0.85F * t->hv;
    // the second and third trail the first (up, back, to the side), so the crosshair finds one
    static const f32 ox[MAXV] = { 0.0F, -1.0F, 0.8F }, oy[MAXV] = { 0.0F, 0.55F, -0.35F }, oz[MAXV] = { 0.0F, -0.8F, 0.6F };
    return (Vec3){ t->x_v + ox[i] * sp, victim_y(t, k) + oy[i] * t->hv * 0.5F, oz[i] * sp * 0.8F };
}

// The winner's pad at step K since RUNUP's first (negative: the steps before, in place): running left all through; the jump's press at n_press held X_HOLD
// steps (a full hop); the double jump's press at n_dj (-1: none yet, the dry run's first pass).
static SmPad winner_pad_n(s32 K, s32 n_dj)
{
    SmPad p;
    memset(&p, 0, sizeof p);
    p.sx = -127;
    const s32 np = G.n_press > 0 ? G.n_press : N_PRESS;
    if (K >= np && K < np + X_HOLD) p.buttons |= SM_PAD_X;
    if (n_dj >= 0 && K >= n_dj && K < n_dj + 2) p.buttons |= SM_PAD_X;
    return p;
}

// One scripted step of the actor world (state n -> n + 1): the winner's pad, nothing else. Nobody is moved except the winner before RUNUP: it runs in
// place (put back where the run starts after every step), so RUN's run is as long as its shot and the floor never ends under it. The places the shots
// want are reached at draw time by shifting the camera (actor_shift), so each game's own pose matrices stay consistent.
static void actor_step(Sim *sim, s32 n)
{
    Trick *t = &G;
    SmPad pads[SM_MAX_PORTS];
    memset(pads, 0, sizeof pads);
    if (t->port_w >= 0 && t->port_w < SM_MAX_PORTS) pads[t->port_w] = winner_pad_n(n - t->k_ru0, t->n_dj);
    sim->world.tick = (u32)(n + 1000);
    sim_step_pads(sim, pads, SM_MAX_PORTS);
    sim->world.rules.lap = 1;
    if (n < t->k_ru0) {
        Entity *w = ent(sim, t->ent_w);
        if (w) put(w, (Vec3){ t->x_start, w->posture.pos.y, w->posture.pos.z });
    }
    for (s32 i = 0; i < t->nv; i++) {   // the tumble's own turning (the game spins a fighter by its flight) is left out: it falls the right way up
            Entity *e = ent(sim, t->ent_v[i]);
            if (e) e->posture.rot = (Vec3){ 0, 0, 0 };
        }
}

// The winner's wanted place at state n given where the sim has it: RUN's constant-speed line (one number, the run's distance), then its own through the
// jump, then hanging and drifting toward the victims after the double jump's apex.
static Vec3 winner_want(const Trick *t, f32 n, Vec3 actual)
{
    const f32 K = n - (f32)t->k_ru0;
    if (K < 0.0F) return (Vec3){ t->x_start - t->v_run * K, actual.y, actual.z };   // (earlier = further right: it reaches x_start as RUNUP begins)
    if (t->k_hold <= 0 || K < (f32)t->k_hold) return actual;
    const f32 dk = K - (f32)t->k_hold;
    const f32 kspan = (sim_time_at(t, t_of(MLG_NOSCOPE)) - (f32)t->k_ru0) - (f32)t->k_hold;
    const f32 e = smooth(dk / (kspan > 1.0F ? kspan : 1.0F));
    const f32 bob = 0.05F * t->hw * sinf(dk * 0.045F);
    return (Vec3){ t->x_h - t->trav * e, t->y_h + bob, 0.0F };
}

static bool actor_build(const FSession *s, const World *hit)
{
    const MatchAssets *as = fsession_match_assets(s);
    if (!as) return false;
    const MatchDesc *d = &s->st.desc;
    Trick *t = &G;
    t->sim = calloc(1, sizeof(Sim)), t->prev = calloc(1, sizeof(Sim)), t->init = calloc(1, sizeof(Sim));
    Sim *sim = t->sim;
    if (!t->sim || !t->prev || !t->init) return false;
    sim_init(sim, as, 7, FSESSION_ENTITY_CAP);
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < SM_MAX_PORTS; p++)
        if (d->slot[p].active) {
            sim_set_input_opts(sim, p, &d->slot[p].input);
            sim_set_loadout(sim, p, d->slot[p].loadout);
        }
    SimSlot slots[SESSION_MAX_PLAYERS];
    s32 n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (!d->slot[p].active) continue;
        const s32 chr = asset_char_for(as, fsession_sm_game(d->slot[p].game), d->slot[p].kind);
        if (chr < 0) continue;
        slots[n++] = (SimSlot){ (CharId)chr, p };
    }
    if (n < 2 || !sim_start_match(sim, slots, n)) return false;
    sim->world.rules.lap = 1;
    // who is who: the winner is the final blow's attacker's player
    t->port_w = -1;
    const World *hw = hit;   // (the match at the hit, from the director: never the session's own World)
    if (s->st.closeup_attacker >= 0 && s->st.closeup_attacker < hw->nentities) t->port_w = hw->entities[s->st.closeup_attacker].fighter.port;
    s32 vic_port = -1;
    if (s->st.closeup_victim >= 0 && s->st.closeup_victim < hw->nentities) vic_port = hw->entities[s->st.closeup_victim].fighter.port;
    bool has_w = false;
    for (s32 i = 0; i < sim->world.nentities; i++)
        if (sim->world.entities[i].kind == SM_KIND_FIGHTER && sim->world.entities[i].fighter.port == t->port_w) has_w = true;
    if (!has_w) t->port_w = slots[0].port;
    if (vic_port == t->port_w) vic_port = -1;
    t->ent_w = -1, t->nv = 0, t->nx = 0;
    for (s32 i = 0; i < sim->world.nentities; i++) {
        const Entity *e = &sim->world.entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        if (e->fighter.port == t->port_w && e->fighter.role == SM_BODY_LEADER) t->ent_w = i;
        else if (e->fighter.port == t->port_w) t->ent_x[t->nx < 8 ? t->nx++ : 7] = i;
        else if (e->fighter.role == SM_BODY_LEADER && t->nv < MAXV) t->ent_v[t->nv++] = i;
        else if (t->nx < 8) t->ent_x[t->nx++] = i;
    }
    if (t->ent_w < 0 || t->nv < 1) return false;
    // the dead victim (the one the final blow hits) first: it is the one the crosshair finds
    for (s32 i = 1; i < t->nv; i++)
        if (sim->world.entities[t->ent_v[i]].fighter.port == vic_port) {
            const s32 tmp = t->ent_v[0];
            t->ent_v[0] = t->ent_v[i], t->ent_v[i] = tmp;
        }
    // settle (standing)
    SmPad idle[SM_MAX_PORTS];
    memset(idle, 0, sizeof idle);
    for (s32 i = 0; i < 24; i++) sim_step_pads(sim, idle, SM_MAX_PORTS);
    // the geometry: the widest solid floor of the stage
    const Stage *st = world_stage(&sim->world);
    if (!st) return false;
    f32 best = -1.0F;
    t->xl = st->bounds.left, t->xr = st->bounds.right, t->yf = 0.0F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            if (stage_line_flags(st, l, i) & SM_SURF_PASS) continue;
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            const f32 span = fabsf(b.x - a.x);
            if (span > best) best = span, t->xl = a.x < b.x ? a.x : b.x, t->xr = a.x < b.x ? b.x : a.x, t->yf = a.x < b.x ? a.y : b.y;
        }
    }
    if (best < 0.0F) return false;
    Vec3 c;
    f32 h;
    t->hv = t->hw = 10.0F;
    if (body_box(&sim->world, t->ent_v[0], &c, &h)) t->hv = h * HFIX;
    if (body_box(&sim->world, t->ent_w, &c, &h)) t->hw = h * HFIX;
    // the dry run (on a copy, the victims far away): the winner runs in place WARM steps at the floor's right (as RUN's steps do), then free. It measures the run's
    // speed and the ground covered by the jump's press, the first jump's take-off and rise (the slow rise's plan), and where the double jump, pressed where that
    // rise ends, peaks (the hold). Pass 1 has no double jump; pass 2 starts from pass 1's copy just after the jump button's release and has it.
    memcpy(t->init, sim, sizeof(Sim));
    t->dry = true;
    // pass 0 measures the squat (the steps from the press to the take-off) with the first guess; the next move the press so the take-off lands on beat 8
    enum { DRY_MAX = N_PRESS_MAX + 160 };
    static f32 dx[DRY_MAX + 2], dy[DRY_MAX + 2];
    s32 m_end = DRY_MAX, m_to = -1, nbox = 0, m_snap = 0;
    f32 cy_sum = 0.0F, ch_sum = 0.0F;
    t->n_press = N_PRESS;
    for (s32 pass = 0; pass < 4; pass++) {
    memcpy(sim, t->init, sizeof(Sim));
    for (s32 i = 0; i < t->nv; i++) {
        Entity *e = ent(sim, t->ent_v[i]);
        if (e) put(e, (Vec3){ t->xl - 60.0F * t->hv, t->yf + 4.0F * t->hv, 0.0F });
    }
    Entity *w = ent(sim, t->ent_w);
    const f32 xa = t->xr - 0.06F * (t->xr - t->xl);
    put(w, (Vec3){ xa, w->posture.pos.y, 0.0F });
    w->posture.facing = -1;
    m_snap = t->n_press + X_HOLD + 1;
    for (s32 K = -WARM; K < 0; K++) {
        SmPad pads[SM_MAX_PORTS];
        memset(pads, 0, sizeof pads);
        pads[t->port_w] = winner_pad_n(K, -1);
        sim_step_pads(sim, pads, SM_MAX_PORTS);
        Entity *ww = ent(sim, t->ent_w);
        put(ww, (Vec3){ xa, ww->posture.pos.y, 0.0F });
    }
    dx[0] = ent(sim, t->ent_w)->posture.pos.x, dy[0] = ent(sim, t->ent_w)->posture.pos.y;
    m_end = t->n_press + 160, m_to = -1, nbox = 0, cy_sum = ch_sum = 0.0F;
    for (s32 K = 0; K < t->n_press + 160; K++) {
        if (K == m_snap) memcpy(t->prev, sim, sizeof(Sim));   // (the state after m_snap steps: pass 2's start)
        SmPad pads[SM_MAX_PORTS];
        memset(pads, 0, sizeof pads);
        pads[t->port_w] = winner_pad_n(K, -1);
        sim_step_pads(sim, pads, SM_MAX_PORTS);
        const Entity *ww = ent(sim, t->ent_w);
        dx[K + 1] = ww->posture.pos.x, dy[K + 1] = ww->posture.pos.y;
        if (K < t->n_press) {
            Vec3 bc;
            f32 bh;
            if (body_box(&sim->world, t->ent_w, &bc, &bh)) cy_sum += bc.y - ww->posture.pos.y, ch_sum += bh, nbox++;
        }
        const s32 m = K + 1;
        if (m > t->n_press && m_to < 0 && dy[m] > dy[m - 1] + 1e-4F) m_to = m;
        if (m_to >= 0 && m > m_to && dy[m] <= dy[m - 1] + 1e-5F && m > m_snap) {   // the first non-rising state after the take-off: the apex was the one before
            m_end = m - 1;
            break;
        }
    }
    if (pass < 3) {   // the take-off on the player's beat 8: the press moved by the difference (the squat is the game's own; a run's phase can change it a
                      // step or two, so up to three corrections)
        if (m_to < 0) break;
        const s32 want = (s32)((mlgcine_beat(8) - t_of(MLG_RUNUP)) * 60.0F + 0.5F);
        s32 np = t->n_press + (want - m_to);
        if (np < 4) np = 4;
        if (np > N_PRESS_MAX) np = N_PRESS_MAX;
        if (np == t->n_press) break;
        t->n_press = np;
    }
    }
    if (m_to < 0 || m_end <= m_to + 4) return false;   // (a fighter that never leaves the ground: the caller falls back)
    const s32 rise_n = m_end - m_to;
    const f32 tS = t_of(MLG_SPIN), tR = t_of(MLG_RUNUP);
    f32 d_av = (tS - tR) - (f32)m_to / 60.0F;
    if (d_av < 0.25F) d_av = 0.25F;
    // the shot's frame: the fighter's drawn box sets its height (hips to feet about 62 % of it, the feet 34 % up); the rise the cut may reach keeps the feet inside it
    const f32 boxh = nbox ? ch_sum / (f32)nbox : t->hw / HFIX;
    t->yn = m_end - (m_to - 1);
    if (t->yn > 188) t->yn = 188;
    for (s32 j = 0; j <= t->yn; j++) t->ytab[j] = dy[m_to - 1 + j] - dy[m_to - 1];
    const f32 Dw = 60.0F * d_av;   // real ticks from the take-off to the cut
    const f32 ymax = 0.93F * t->ytab[t->yn];   // (the cut stays just short of the jump's top)
    // the frame (hips to feet 62 % of it for a long jump, up to 75 % for a short one, so the rise at 0.45 % of the frame a tick fits the jump)
    t->ru_V = RU_V_K * boxh;
    {
        const f32 vmax = 0.92F * (ymax - t->ytab[1]) / (0.0045F * Dw);
        if (t->ru_V > vmax) t->ru_V = vmax;
        if (t->ru_V < 1.25F * boxh) t->ru_V = 1.25F * boxh;
    }
    f32 Rt = 0.55F * t->ru_V;
    if (Rt > ymax) Rt = ymax;
    f32 vf = 0.0075F * t->ru_V;    // the rise's last speed: a constant (units a tick), well over 0.4 % of the frame
    if (vf * Dw > 0.92F * (Rt - t->ytab[1])) vf = 0.92F * (Rt - t->ytab[1]) / Dw;
    t->ru_vf = vf;
    t->ru_H1 = (Rt - t->ytab[1] - vf * Dw) / (1.0F - expf(-Dw / RU_TAU));
    const f32 P = yinv(t, Rt);   // (the steps after the take-off state the cut has reached)
    t->m_to = m_to;
    t->s_cut = (f32)m_to + P;
    t->n_dj = (s32)ceilf(t->s_cut);
    if (t->n_dj < m_snap) t->n_dj = m_snap;
    if (t->n_dj > m_end) t->n_dj = m_end;
    {   // the height gained at the cut (interpolated)
        const s32 f = (s32)floorf(t->s_cut);
        const f32 fr = t->s_cut - (f32)f;
        t->rise_cut = lerpf(dy[f], dy[f + 1 <= m_end ? f + 1 : f], fr) - dy[0]; (void)Rt;
    }
    // pass 2: from the copy at m_snap, with the double jump pressed at n_dj; its apex is the hold
    memcpy(sim, t->prev, sizeof(Sim));
    t->holding = false, t->k_hold = 0;
    f32 y_last = dy[m_snap];
    for (s32 K = m_snap; K < t->n_dj + 150 && !t->holding; K++) {
        SmPad pads[SM_MAX_PORTS];
        memset(pads, 0, sizeof pads);
        pads[t->port_w] = winner_pad_n(K, t->n_dj);
        sim_step_pads(sim, pads, SM_MAX_PORTS);
        const Entity *ww = ent(sim, t->ent_w);
        const s32 m = K + 1;
        const f32 yn = ww->posture.pos.y;
        if ((m > t->n_dj + 4 && yn < y_last - 1e-5F) || m >= t->n_dj + 149)   // (the apex; a double jump that keeps rising: hold where it is)
            t->holding = true, t->k_hold = m, t->x_h = ww->posture.pos.x, t->y_h = yn;
        y_last = yn;
    }
    const f32 run = dx[0] - dx[t->n_press];   // the ground the run covers before the press (leftward: positive)
    t->v_run = run / (f32)t->n_press;
    t->run_cy = nbox ? cy_sum / (f32)nbox : 0.5F * t->hw, t->run_h = nbox ? ch_sum / (f32)nbox : t->hw / HFIX;
    t->dxh = t->x_h - dx[t->n_press], t->dyh = t->y_h - dy[0];
    const f32 dx_to = dx[m_to] - dx[t->n_press], y0 = dy[0];
    memcpy(sim, t->init, sizeof(Sim));
    t->dry = false;
    t->k_ru0 = (s32)ceilf((t_of(MLG_RUN) - t_of(MLG_FALL)) * 60.0F * SLOW + (t_of(MLG_RUNUP) - t_of(MLG_RUN)) * 60.0F);
    // the plan: the press near the ledge, the winner's hold, the victims beyond it
    t->x_jump = t->xl + 0.55F * t->hw;
    t->x_start = t->x_jump + run;
    if (t->x_start > t->xr - 0.04F * (t->xr - t->xl)) {   // a floor too short for the run: it starts at the floor's right and presses further out
        t->x_start = t->xr - 0.04F * (t->xr - t->xl);
        t->x_jump = t->x_start - run;
    }
    t->x_to = t->x_jump + dx_to, t->y_floor = y0;
    t->x_h = t->x_jump + t->dxh;
    t->y_h = y0 + t->dyh;
    t->trav = 4.2F * t->hw;
    const f32 x_end = t->x_h - t->trav;
    t->x_v = x_end - POV_NEAR * t->hv;
    t->y_v1 = t->y_h + 0.2F * t->hw - POV_NEAR * t->hv * 0.30F;   // the crosshair looks down about 17 degrees
    t->y_v0 = t->y_v1 + 1.6F * t->hv;
    if (t->y_v0 < t->yf + 0.6F * t->hv) t->y_v0 = t->yf + 0.6F * t->hv;
    t->k_shot = sim_time_at(t, t_of(MLG_NOSCOPE));
    if (getenv("SM_TRICK_DEBUG")) fprintf(stderr, "mlg: runup: m_to %d rise %d P %.1f V %.1f s_cut %.1f n_dj %d rise_cut %.1f hw %.1f v_run %.2f k_ru0 %d\n", (int)m_to, (int)rise_n, (double)P, (double)t->ru_V, (double)t->s_cut, (int)t->n_dj, (double)t->rise_cut, (double)t->hw, (double)t->v_run, (int)t->k_ru0);
    // the winner at the start of its run (it stays there, running, until RUNUP), the victims in the air; the clips run
    Entity *w2 = ent(sim, t->ent_w);
    put(w2, (Vec3){ t->x_start, w2->posture.pos.y, 0.0F });
    w2->posture.facing = -1;
    for (s32 i = 0; i < t->nv; i++) {   // the victims in the air beyond the stage's left (their real fall runs; the camera shift places them)
        Entity *e = ent(sim, t->ent_v[i]);
        if (e) {   // (placed through the game's own wake, so a fighter beyond the floor falls for real: its fall motion plays, a victim isn't left standing)
            const f32 px = t->xl - (4.0F + 2.0F * (f32)i) * t->hv, py = t->yf + 6.0F * t->hv;
            if ((e->game == SM_GAME_SSB64 || !launch_victim(sim, e, px, py, -1, 0.0F, 0.0F)) && !sim_place_body(sim, e, px, py, -1)) put(e, (Vec3){ px, py, 0.0F }), e->posture.facing = -1;
        }   // (toward the left: the FALL camera meets the face there; the glasses sit right on this side)
    }
    for (s32 i = 0; i < t->nx; i++) {
        Entity *e = ent(sim, t->ent_x[i]);
        if (e) put(e, (Vec3){ t->xl - (9.0F + 2.0F * (f32)i) * t->hv, t->yf + 6.0F * t->hv, 0.0F });
    }
    for (s32 k = -PREROLL; k < 0; k++) {
        SmPad pads[SM_MAX_PORTS];
        memset(pads, 0, sizeof pads);
        sim_step_pads(sim, pads, SM_MAX_PORTS);
    }
    memcpy(t->init, sim, sizeof(Sim));
    memcpy(t->prev, sim, sizeof(Sim));
    t->k = 0;
    t->ok = true;
    if (getenv("SM_TRICK_DEBUG")) fprintf(stderr, "mlg: trick: hv %.2f hw %.2f floor %.1f..%.1f y %.2f jump x %.2f run %.2f hold dx %.2f dy %.2f k_hold %d victims x %.2f y %.2f -> %.2f\n", (double)t->hv, (double)t->hw, (double)t->xl, (double)t->xr, (double)t->yf, (double)t->x_jump, (double)run, (double)t->dxh, (double)t->dyh, (int)t->k_hold, (double)t->x_v, (double)t->y_v0, (double)t->y_v1);
    t->match = s->st.match_count;
    return true;
}

// Bring the actor to step k + 1 (sim) and k (prev): forward steps, or from the start.
static void actor_to(s32 k)
{
    Trick *t = &G;
    if (k < 0) k = 0;
    if (t->k > k + 1 || t->k < 0) {
        memcpy(t->sim, t->init, sizeof(Sim));
        memcpy(t->prev, t->init, sizeof(Sim));
        t->k = 0;
    }
    while (t->k < k + 1) {
        memcpy(t->prev, t->sim, sizeof(Sim));
        actor_step(t->sim, t->k);
        t->k++;
    }
}

static f32 sim_time(f32 T) { return sim_time_at(&G, T); }

// ---- the poses (centres, eyes, the camera) ----
typedef struct TPose {
    Vec3 vc[MAXV];       // the victims' centres
    Vec3 wc, weye;       // the winner's centre and eye
    Vec3 wpos;           // the winner's origin (its feet) where the shot has it
    f32 wh;
} TPose;

static Vec3 lerp_centre(const Trick *t, s32 e, f32 a, f32 *h)
{
    Vec3 c1 = { 0 }, c0 = { 0 };
    f32 h1 = 10.0F, h0 = 10.0F;
    body_box(&t->sim->world, e, &c1, &h1);
    body_box(&t->prev->world, e, &c0, &h0);
    *h = h1;
    return vlerp(c0, c1, a);
}

// Where the sim has an actor minus where the shot wants it (the camera is shifted by this to draw the actor there), at alpha a between the
// states n = k - 1 and n + 1.
static Vec3 actor_shift(const Trick *t, bool winner, s32 vi, f32 a)
{
    const s32 e = winner ? t->ent_w : t->ent_v[vi];
    const f32 n = (f32)(t->k - 1);
    const Vec3 a0 = t->prev->world.entities[e].posture.pos, a1 = t->sim->world.entities[e].posture.pos;
    Vec3 d0, d1;
    if (winner) d0 = winner_want(t, n, a0), d1 = winner_want(t, n + 1.0F, a1);
    else d0 = victim_pos(t, vi, n), d1 = victim_pos(t, vi, n + 1.0F);
    return vsub(vlerp(a0, a1, a), vlerp(d0, d1, a));
}

static TPose pose_at(f32 a)
{
    Trick *t = &G;
    TPose p;
    memset(&p, 0, sizeof p);
    for (s32 i = 0; i < t->nv; i++) {
        f32 h;
        p.vc[i] = vsub(lerp_centre(t, t->ent_v[i], a, &h), actor_shift(t, false, i, a));
    }
    f32 h;
    p.wc = vsub(lerp_centre(t, t->ent_w, a, &h), actor_shift(t, true, 0, a));
    p.wh = h;
    p.wpos = vsub(vlerp(t->prev->world.entities[t->ent_w].posture.pos, t->sim->world.entities[t->ent_w].posture.pos, a), actor_shift(t, true, 0, a));
    p.weye = (Vec3){ p.wc.x - 0.10F * h, p.wc.y + 0.34F * h, p.wc.z };
    return p;
}

// The camera's roll that holds the victim's game pose upright through FALL: the games' tumbles lie the body along its flight, which the view
// from the side turns on its head in some of them (degrees; the slow roll comes on top).
static f32 fall_roll(const Trick *t)
{
    const Entity *e = t->ent_v[0] >= 0 ? &t->sim->world.entities[t->ent_v[0]] : NULL;
    if (!e) return 0.0F;
    return e->game == SM_GAME_BRAWL ? 90.0F : 0.0F;   // (a Brawl fighter's damage-fly pose lies 35 to 65 degrees off upright from here; 90 is the middle of those)
}

#define NBURST 4
static void burst_times(f32 out[NBURST], f32 t_shot, f32 t_end);

typedef struct View {
    CameraPersp cam;
    f32 scope;           // 0..1 how much of the scope shows (the mask's weight)
    f32 drop;            // 0..1 the scope dropping away
    bool hide_winner;
    bool hide_victims;
    bool graded;         // the stills' grade is on (to the shot: the flash of the shot is the colour coming back)
    bool bars;           // the stills' letterbox (FALL, RUN)
    bool stage;          // the stage's silhouette is drawn (RUNUP only)
    bool corridor;       // (copies of the stage at other depths: not any more)
    f32 cut_tk;          // ticks since the last hard cut whose flash and split the grade carries (>= 9: none)
    f32 roll;            // degrees
    Vec3 vcentre;        // the victims' middle (the blast's place)
    f32 walpha;          // the winner's opacity
    f32 front_yaw, front_pitch;   // the sky's front (where the backdrop's spiral sits): toward the victims
    f32 rain_t;          // the backdrop's pictures' clock
    f32 rise;            // their streak, in a fall
    f32 dist;            // RUN: the run's distance along its line (the one number its camera follows; the speed lines and the pictures read it)
} View;

static f32 s_alpha;   // the frame's interpolation between the actor's two states (set by trick_draw)
static f32 s_aspect = 1.78F;   // the frame's (set by trick_draw): the camera script frames by it
static f32 aspect_hint(void) { return s_aspect; }
static Vec3 dir_of(f32 yaw, f32 pitch) { return (Vec3){ cosf(pitch) * cosf(yaw), sinf(pitch), cosf(pitch) * sinf(yaw) }; }

// The take-off's time (song seconds) and the screen shake after it.
static f32 t_takeoff(const Trick *t) { return t_of(MLG_RUNUP) + (f32)t->m_to / 60.0F; }

// The hard cuts that carry the stills' flash (song seconds): FALL's start and its angles, RUN's start and its angles.
static f32 last_cut(f32 T)
{
    const f32 cuts[6] = { t_of(MLG_FALL), FALL_CUT_1, FALL_CUT_2, t_of(MLG_RUN), RUN_CUT_1, RUN_CUT_2 };
    f32 c = -1.0F;
    for (s32 i = 0; i < 6; i++)
        if (T >= cuts[i]) c = cuts[i];
    return c;
}

// Where a fighter's head is (stage units, as the sim has it): the mean of its live hurtboxes of the highest placement (the games mark the head and neck
// "high"), the body's top when they don't tell (all alike). A tumble lies the body any way, so the face is found by this, not by a fixed offset.
static Vec3 head_in(const World *w, s32 e)
{
    const Entity *en = &w->entities[e];
    u8 hi = 0, lo = 255;
    for (u32 k = 0; k < SM_HURTBOXES; k++) {
        if (!gameend_hurt_live(en, k)) continue;
        if (en->hit.hurt[k].placement > hi) hi = en->hit.hurt[k].placement;
        if (en->hit.hurt[k].placement < lo) lo = en->hit.hurt[k].placement;
    }
    const f32 k = sm_units_to_stage(world_assets(w), (GameId)en->game, w->rules.xg_size);
    Vec3 sum = { 0, 0, 0 };
    s32 n = 0;
    if (hi > lo)
        for (u32 q = 0; q < SM_HURTBOXES; q++)
            if (gameend_hurt_live(en, q) && en->hit.hurt[q].placement == hi) sum = vadd(sum, en->hit.hurt[q].pos), n++;
    Vec3 c0 = { 0 };
    f32 h0 = 0.0F;
    gameend_body_box(w, e, 1.0F, &c0, &h0);
    if (!n) return (Vec3){ c0.x, c0.y + 0.25F * h0 * 1.5F, c0.z };
    const Vec3 hd = vmul(sum, k / (f32)n);
    Vec3 d = vmul(vsub(hd, c0), 2.4F);   // (the bone is the neck's: the face is further out along the body)
    const f32 dl = vlen(d), dmax = 0.6F * h0;
    if (dl > dmax) d = vmul(d, dmax / dl);   // (never far from the body: a mark that isn't the head must not carry the frame off it)
    return vadd(c0, d);
}

// FALL: three angles on the song's accents, each with a slow drift of its own, tilted as the stills are. The victim falls in the world (victim_pos); the
// camera of an angle is anchored where its victim was as the angle began, so the fall reads against it.
static void fall_view(const Trick *t, f32 T, const TPose *p, View *v)
{
    const f32 hv = t->hv, tF = t_of(MLG_FALL), tRn = t_of(MLG_RUN);
    const s32 ang = T < FALL_CUT_1 ? 0 : T < FALL_CUT_2 ? 1 : 2;
    const f32 a0 = ang == 0 ? tF : ang == 1 ? FALL_CUT_1 : FALL_CUT_2, a1 = ang == 0 ? FALL_CUT_1 : ang == 1 ? FALL_CUT_2 : tRn;
    const f32 fl = clamp01((T - a0) / (a1 - a0));
    const f32 az = PI_F - 0.80F;   // the camera's side: out in the void, in front of the victim's face, and toward the viewer
    const Vec3 us = { cosf(az), 0.0F, sinf(az) };
    // where the victim was as the angle began (its centre now less the fall since)
    const f32 dy = victim_pos(t, 0, sim_time_at(t, T)).y - victim_pos(t, 0, sim_time_at(t, a0)).y;
    const Vec3 anchor = { p->vc[0].x, p->vc[0].y - dy, p->vc[0].z };
    const f32 tall = t->ent_v[0] >= 0 && t->sim->world.entities[t->ent_v[0]].game <= SM_GAME_MELEE ? 1.0F : 1.12F;   // (the later games' bodies are smaller against their hurtbox extent)
    CameraPersp c = { 0 };
    f32 roll;
    if (ang == 0) {   // low and close, looking up past the body, a drift down and round
        c.eye = vadd(anchor, vadd(vmul(us, (0.62F + 0.22F * fl) * hv * tall), (Vec3){ 0.0F, (-0.62F - 0.34F * fl) * hv, 0.0F }));
        c.at = vadd(p->vc[0], (Vec3){ 0.0F, 0.12F * hv, 0.0F });
        c.fovy_deg = 66.0F;
        roll = 12.0F + 9.0F * fl;
        v->rise = 0.12F;
    } else if (ang == 1) {   // from above: the body falls away beneath, the pictures streaming up past
        c.eye = vadd(anchor, vadd(vmul(us, (0.50F - 0.20F * fl) * hv), (Vec3){ 0.0F, (1.00F + 0.40F * fl) * hv * tall, 0.0F }));
        c.at = p->vc[0];
        c.fovy_deg = 50.0F;
        roll = -12.0F + 7.0F * fl;
        v->rise = 0.45F;
    } else {   // tight: the face and the glasses, pushing in
        const Vec3 head = vsub(vlerp(head_in(&t->prev->world, t->ent_v[0]), head_in(&t->sim->world, t->ent_v[0]), s_alpha), actor_shift(t, false, 0, s_alpha));
        c.eye = vadd(head, vadd(vmul((Vec3){ sinf(0.45F - 0.9F * fl), 0.0F, cosf(0.45F - 0.9F * fl) }, (1.45F - 0.12F * fl) * hv), (Vec3){ 0.0F, 0.04F * hv, 0.0F }));
        c.at = head;
        c.fovy_deg = 48.0F;
        roll = 9.0F - 14.0F * fl;
        v->rise = 0.10F;
    }
    v->cam = c;
    v->roll = roll + fall_roll(t);
    v->front_yaw = atan2f(-sinf(az), -cosf(az)), v->front_pitch = -0.04F;
    v->rain_t = 1000.0F - (T - tF) * 3.0F;
    v->hide_winner = true;
    v->bars = true;
}

// RUN: three angles cut on the player's beats 4, 5 and 6, each following ONE number, the distance run along the line (a constant speed the dry run measured),
// put at the wanted position of the actor (winner_want: the same line), and nothing else: the body bobs in the picture, the camera does not.
//   0  straight at the lens, close, telephoto, level at the chest
//   1  from the side, tracking at the runner's pace, a little ahead of it (the space it runs into), telephoto
//   2  low and close at three quarters in front, wide, looking up past the knees, drifting round
static void run_view(const Trick *t, f32 T, View *v)
{
    const f32 hw = t->hw, tRn = t_of(MLG_RUN);
    const f32 steps = (T - tRn) * 60.0F;
    const f32 x_run = t->x_start - t->v_run * (sim_time_at(t, T) - (f32)t->k_ru0);   // the runner's place on the line (the same number winner_want uses)
    const s32 ang = T < RUN_CUT_1 ? 0 : T < RUN_CUT_2 ? 1 : 2;
    const f32 a0 = ang == 0 ? tRn : ang == 1 ? RUN_CUT_1 : RUN_CUT_2, a1 = ang == 0 ? RUN_CUT_1 : ang == 1 ? RUN_CUT_2 : t_of(MLG_RUNUP);
    const f32 fl = clamp01((T - a0) / (a1 - a0));
    const f32 rh = t->run_h;
    CameraPersp c = { 0 };
    if (ang == 0) {
        const f32 tn = tanf(RUN_FOV * 0.5F * PI_F / 180.0F);
        const f32 vis = 1.25F * rh, dst = 0.5F * vis / tn;   // the picture's height in world units, the distance for it
        const f32 ey = t->y_floor + 0.66F * rh;   // (chest and face height, level: the frame runs from about the waist to above the head)
        c.eye = (Vec3){ x_run - dst, ey, 0.0F };   // (the runner runs toward -x: the camera is ahead of it)
        c.at = vadd(c.eye, (Vec3){ 1.0F, 0.0F, 0.0F });
        c.fovy_deg = RUN_FOV;
        v->roll = 4.0F * sinf(steps * 0.01F + 0.6F);
        v->front_yaw = 0.0F, v->front_pitch = 0.0F;
    } else if (ang == 1) {
        const f32 fov = 34.0F, tn = tanf(fov * 0.5F * PI_F / 180.0F);
        const f32 vis = 1.55F * rh, dst = 0.5F * vis / tn;
        const f32 lead = (0.30F - 0.10F * fl) * rh;   // (the frame's middle ahead of the runner)
        const Vec3 at = { x_run - lead, t->y_floor + 0.52F * rh, 0.0F };
        c.eye = (Vec3){ at.x + 0.12F * rh, t->y_floor + 0.40F * rh, dst };   // (the viewer's side, a little behind it, a little low)
        c.at = at;
        c.fovy_deg = fov;
        v->roll = -3.0F + 2.0F * sinf(steps * 0.02F);
        v->front_yaw = -0.5F * PI_F, v->front_pitch = 0.0F;
    } else {
        const f32 az = 0.55F + 0.30F * fl;   // (the camera's bearing from the runner's front, toward the viewer: it drifts round)
        const Vec3 feet = { x_run, t->y_floor, 0.0F };
        const f32 r = (1.05F - 0.15F * fl) * rh;
        c.eye = vadd(feet, (Vec3){ -cosf(az) * r, 0.10F * rh, sinf(az) * r });
        c.at = vadd(feet, (Vec3){ -0.10F * rh, 0.62F * rh, 0.0F });
        c.fovy_deg = 62.0F;
        v->roll = -7.0F + 4.0F * fl;
        v->front_yaw = atan2f(c.at.z - c.eye.z, c.at.x - c.eye.x), v->front_pitch = 0.0F;
    }
    v->cam = c;
    v->dist = t->v_run * steps;
    v->rain_t = 1000.0F + 0.5F * v->dist / (hw > 1.0F ? hw : 1.0F);
    v->rise = 0.0F;
    v->hide_winner = false, v->hide_victims = true;
    v->bars = true;
}

// SPIN and POV's turn: the angle (radians) the orbit's yaw is still to turn before it rests on the victims at the shot, at song second T. `delta` is where
// the orbit starts (straight behind the winner) less the aim, 0 .. 2 pi. On each of the player's beats 10 .. 18 the remainder is a whole number of turns (the
// victims centred in the crosshair; 0 on beat 18, the shot): a cubic between beats, its speed at each beat half the turn's mean (it whips round between the
// beats and eases as it passes the victims, so they hold in the crosshair for a few frames), the same at the shot (still fast there: about 1.4 turns a second). Before beat 10 it holds still SPIN_HOLD
// into SPIN, then winds up from rest to beat 10's speed over a whole number of turns (plus delta). After the shot it runs out over SPIN_EXIT_TAU (negative).
static f32 beat_speed(s32 j)   // rad/s at beat j (10 .. 18)
{
    const f32 dl = j < 18 ? mlgcine_beat(j + 1) - mlgcine_beat(j) : 0.0F, dr = j > 10 ? mlgcine_beat(j) - mlgcine_beat(j - 1) : 0.0F;
    const f32 d = dl > 0.0F && dr > 0.0F ? 0.5F * (dl + dr) : dl > 0.0F ? dl : dr;
    const f32 ease = j == 10 ? 0.75F : 0.5F;   // (half the mean as it passes each victim: they hold in the crosshair a few frames; beat 10 is the wind-up's end)
    return ease * 2.0F * PI_F / d;
}
static f32 spin_phi(f32 T, f32 delta)
{
    const f32 b10 = mlgcine_beat(10), b18 = mlgcine_beat(18), ts0 = t_of(MLG_SPIN) + SPIN_HOLD;
    if (T >= b18) {
        const f32 v = beat_speed(18);
        return -v * SPIN_EXIT_TAU * (1.0F - expf(-(T - b18) / SPIN_EXIT_TAU));
    }
    if (T >= b10) {
        s32 j = 10;
        while (j < 17 && T >= mlgcine_beat(j + 1)) j++;
        const f32 t0 = mlgcine_beat(j), t1 = mlgcine_beat(j + 1), L = t1 - t0, x = (T - t0) / L;
        const f32 p0 = 2.0F * PI_F * (f32)(18 - j), p1 = p0 - 2.0F * PI_F, m0 = -beat_speed(j) * L, m1 = -beat_speed(j + 1) * L;
        const f32 x2 = x * x, x3 = x2 * x;
        return (2.0F * x3 - 3.0F * x2 + 1.0F) * p0 + (x3 - 2.0F * x2 + x) * m0 + (-2.0F * x3 + 3.0F * x2) * p1 + (x3 - x2) * m1;
    }
    // the wind-up: A(x) = a x^2 + b x^3 turned by x = 0 .. 1 over L, from rest to beat 10's speed v; its total D = delta + whole turns, chosen nearest v L / 2
    // (between v L / 3 and 2 v L / 3 it speeds up all the way and never overshoots v)
    const f32 L = b10 - ts0, v = beat_speed(10), vL = v * L;
    f32 K = floorf((0.5F * vL - delta) / (2.0F * PI_F) + 0.5F);
    if (K < 0.0F) K = 0.0F;
    const f32 D = delta + 2.0F * PI_F * K, P0 = 16.0F * PI_F + D;
    if (T <= ts0 || L <= 0.0F) return P0;
    const f32 x = clamp01((T - ts0) / L), a = 3.0F * D - vL, b = vL - 2.0F * D;
    return P0 - (a * x * x + b * x * x * x);
}

// The camera at song second T over the actor's poses.
static void view_at(f32 T, f32 a, View *v)
{
    Trick *t = &G;
    memset(v, 0, sizeof *v);
    const f32 tRn = t_of(MLG_RUN), tR = t_of(MLG_RUNUP), tS = t_of(MLG_SPIN), tP = t_of(MLG_POV), tN = t_of(MLG_NOSCOPE);
    const TPose p = pose_at(a);
    const f32 hv = t->hv, hw = t->hw;
    Vec3 vmid = p.vc[0];
    for (s32 i = 1; i < t->nv; i++) vmid = vlerp(vmid, p.vc[i], 0.35F);
    v->vcentre = vmid;
    v->hide_winner = true;
    v->walpha = 1.0F;
    v->graded = T < tN;
    const f32 lc = last_cut(T);
    v->cut_tk = lc < 0.0F ? 99.0F : (T - lc) * 60.0F;

    if (T < tRn) {
        fall_view(t, T, &p, v);
        return;
    }
    if (T < tR) {
        run_view(t, T, v);
        return;
    }
    v->hide_winner = false;
    v->stage = true;
    const Vec3 Ef = (Vec3){ t->x_jump, t->yf + 0.95F * hw, 0.0F };   // (a fixed point at the ledge: the sky's front for the stationary shot)
    const Vec3 vfix = (Vec3){ t->x_v, t->y_v1, 0.0F };
    const f32 yaw_fix = atan2f(vfix.z - Ef.z, vfix.x - Ef.x), pitch_fix = atan2f(vfix.y - Ef.y, sqrtf((vfix.x - Ef.x) * (vfix.x - Ef.x) + (vfix.z - Ef.z) * (vfix.z - Ef.z)));
    const Vec3 E = p.weye;
    const f32 dist_h = sqrtf((E.x - vmid.x) * (E.x - vmid.x) + (E.z - vmid.z) * (E.z - vmid.z));
    const f32 pitch_aim = atan2f(vmid.y - E.y, dist_h > 1e-3F ? dist_h : 1e-3F);
    const f32 yaw_end = atan2f(vmid.z - E.z, vmid.x - E.x);   // toward the victims

    // ---- RUNUP: stationary, low and close at the ledge's corner, the legs and the take-off ----
    if (T < tS) {
        const f32 tau = T - tR;
        // the frame: close and low at the ledge's corner, V high (from the fighter's drawn box: hips to feet about 62 %), the feet 34 % up, the corner near the middle
        const f32 V = t->ru_V;
        const f32 fov = 50.0F, tn = tanf(fov * 0.5F * PI_F / 180.0F);
        const f32 dst = 0.5F * V / tn;
        Vec3 look = { t->xl + 0.10F * V, t->yf + 0.16F * V, 0.0F };
        {   // the press waits for beat 8 (Trick.n_press), so the runner starts further off than the frame: the camera tracks it in (a soft max of the runner's
            // place and the corner's) and settles at the corner before the take-off
            const f32 x_run = t->x_start - t->v_run * (sim_time_at(t, T) - (f32)t->k_ru0) + 0.05F * V, sm = 0.35F * V, d = x_run - look.x;
            look.x += 0.5F * (d + sqrtf(d * d + sm * sm)) - 0.5F * sm;
        }
        const Vec3 dir = vnorm((Vec3){ -0.22F, 0.0F, -0.975F });   // from the viewer's side, a little off the stage's right
        CameraPersp c = { 0 };
        c.eye = vsub(look, vmul(dir, dst));
        c.eye.y = t->yf + 0.30F * V;   // (knee height: a little above the middle, looking a little down)
        c.at = look;
        c.fovy_deg = fov;
        // the take-off's shake: short, decaying, big at this distance
        const f32 ts = T - t_takeoff(t);
        f32 shk = 0.0F;
        if (ts >= 0.0F) shk = expf(-ts * 6.5F);
        const Vec3 sh = { sinf(ts * 83.0F) * 0.050F * V * shk, sinf(ts * 97.0F + 1.0F) * 0.065F * V * shk, sinf(ts * 71.0F + 2.0F) * 0.03F * V * shk };
        c.eye = vadd(c.eye, sh), c.at = vadd(c.at, sh);
        v->cam = c;
        v->roll = 3.0F * sinf(ts * 61.0F) * shk;
        v->front_yaw = yaw_fix, v->front_pitch = pitch_fix;
        v->rain_t = 1000.0F + (T - tR) * 0.8F;
        (void)tau;
        return;
    }

    // ---- SPIN, POV: the orbit that ends at the eyes ----
    v->stage = false;
    v->front_yaw = yaw_end, v->front_pitch = pitch_aim;
    v->rain_t = 1000.0F + (T - tR) * 0.8F;
    (void)tS;
    // the orbit starts straight behind the winner (it faces -x: the camera is at its +x, looking along -x), level with its shoulders
    const f32 yaw0 = PI_F, pitch0 = 0.0F;
    const f32 rad0 = 1.35F * t->run_h;   // (the drawn body is about 1.6 boxes high: the frame holds from the thigh to above the head)
    f32 delta = yaw0 - yaw_end;
    while (delta < 0.0F) delta += 2.0F * PI_F;
    while (delta >= 2.0F * PI_F) delta -= 2.0F * PI_F;
    const f32 yaw = yaw_end + spin_phi(T, delta);   // (on the victims at each of the beats 10 .. 18)
    const f32 bl = smooth((T - ZOOM_AT) / (tP - ZOOM_AT));
    const f32 pitch = lerpf(pitch0, pitch_aim, bl);
    // the camera closes on the winner (who stays in the middle, large, with the world turning behind) to the back of their head, by 41.6 s
    const f32 cl = clamp01((T - ZOOM_AT - SPIN_HOLD) / (tP - ZOOM_AT - SPIN_HOLD));   // (the closing starts after the hold too; on its old clock: ZOOM_AT)
    const f32 uc = clamp01(cl / SPIN_CLOSE);
    // (the camera stays outside the body as it turns, easing in to a little off the head, then closes into the back of it)
    const f32 rad_mid = 0.95F * hw;
    const f32 rad = uc < 0.72F ? lerpf(rad0, rad_mid, smooth(uc / 0.72F)) : rad_mid * (1.0F - smooth((uc - 0.72F) / 0.28F));
    const Vec3 whead = vsub(vlerp(head_in(&t->prev->world, t->ent_w), head_in(&t->sim->world, t->ent_w), s_alpha), actor_shift(t, true, 0, s_alpha));
    const Vec3 sho = vlerp(p.wc, whead, 0.70F);   // (the frame's middle: between the body's centre and its head)   // (the shoulders, then the eyes)
    const Vec3 O = vlerp(sho, E, bl);
    const Vec3 dir = dir_of(yaw, pitch);
    CameraPersp c = { 0 };
    c.eye = vsub(O, vmul(dir, rad));
    c.at = vadd(c.eye, vmul(dir, 4.0F * hv + rad));
    c.fovy_deg = lerpf(SPIN_FOV, POV_FOV, smooth(uc));
    v->walpha = 1.0F;   // (never see-through: a translucent body shows the backdrop ungraded)
    v->hide_winner = rad < fmaxf(0.40F * hw, 0.60F * t->run_h);   // (inside the body's own bulk the lens sees only its inside)   // (the camera is in the back of the head: the body is left out)
    v->scope = smooth((T - (tP - 0.35F)) / 0.5F);
    if (T < tN) {
        v->cam = c;
        return;
    }

    // ---- NOSCOPE ----
    // The shot's kick; the scope is gone by NS_SCOPE_GONE; the explosion is bursting by 0.1 s (it starts NS_BLAST_AT in); at NS_CUT_BACK the cut back to the winner
    // (large, hanging, in the right of the frame, the blast at its left); then a slow orbit, a punch on each burst's beat.
    const f32 ts = T - tN;
    const f32 rc = expf(-ts * 14.0F);
    const f32 fovN = ts < NS_CUT_BACK ? POV_FOV : lerpf(46.0F, 40.0F, smooth(clamp01((ts - NS_CUT_BACK) / 1.2F)));
    const f32 tn = tanf(fovN * 0.5F * PI_F / 180.0F);
    const f32 dN = (0.62F * hw / tn) * (1.0F + 0.05F * sinf(ts * 0.6F));   // the winner about 60 % of the frame's height
    const f32 psi = -0.30F + 0.34F * (1.0F - expf(-ts * 0.5F)) + 0.04F * sinf(ts * 0.9F);   // the slow orbit
    const Vec3 u = vnorm((Vec3){ sinf(psi), 0.10F, cosf(psi) });
    const Vec3 rgt = { cosf(psi), 0.0F, -sinf(psi) };
    const f32 off = 0.34F * aspect_hint() * tn * dN;
    const Vec3 W = (Vec3){ p.wc.x, p.wc.y + 0.05F * hw, p.wc.z };
    const Vec3 atF = vsub(W, vmul(rgt, off));
    const Vec3 eyeF = vadd(atF, vmul(u, dN));
    CameraPersp n = { 0 };
    const Vec3 kick = { 0.0F, 0.05F * hw * rc * sinf(ts * 60.0F), 0.0F };
    if (ts < NS_CUT_BACK) {
        n.eye = vadd(E, kick);
        n.at = vadd(vadd(E, vmul(dir_of(yaw, pitch_aim), 4.0F * hv)), kick);   // (still turning at the shot: it runs out over SPIN_EXIT_TAU)
    } else {
        // a punch on each beat after the cut: the lens pulls in and the frame rolls, decaying
        f32 pn = 0.0F, tb[NBURST];
        burst_times(tb, tN, t_of(MLG_RETURN));
        for (s32 i = 0; i < NBURST; i++)
            if (ts >= tb[i]) pn = fmaxf(pn, expf(-(ts - tb[i]) * 8.0F));
        const Vec3 d = vsub(atF, eyeF);
        n.eye = vadd(vadd(eyeF, vmul(d, 0.05F * pn)), kick);
        n.at = vadd(atF, kick);
        v->roll = 1.6F * pn * sinf(ts * 31.0F);
    }
    n.fovy_deg = fovN;
    v->cam = n;
    if (ts < NS_CUT_BACK) v->roll = 1.4F * sinf(ts * 40.0F) * rc;
    v->scope = ts < NS_SCOPE_GONE ? 1.0F : 0.0F;
    v->drop = clamp01(ts / NS_SCOPE_GONE);
    v->walpha = 1.0F;
    v->hide_winner = ts < NS_CUT_BACK;   // (at the eyes: the body is left out)
    v->hide_victims = ts > NS_BLAST_AT + 0.10F;
    v->front_yaw = yaw_end, v->front_pitch = pitch_aim;
    v->rain_t = 1000.0F + (T - tR) * 0.8F;
    return;
}

// ---- drawing the 2D layers ----
static struct {
    MeshImage *white;
    bool tried;
    u32 nv;
    Tri2dVert v[8192];
} P;

static bool white_up(void)
{
    if (P.white) return true;
    if (P.tried) return false;
    P.tried = true;
    u8 px[4] = { 255, 255, 255, 255 };
    RmImage im = { 1, 1, px };
    P.white = mesh_image_upload(&im, false, false);
    return P.white != NULL;
}

static void flush(Tri2dBlend b)
{
    if (P.nv && white_up()) tri2d_draw(P.white, P.v, P.nv, b);
    P.nv = 0;
}

static void vert(f32 x, f32 y, const f32 c[4])
{
    if (P.nv >= 8190) return;
    Tri2dVert *o = &P.v[P.nv++];
    o->x = x, o->y = y, o->u = 0.5F, o->v = 0.5F;
    for (int k = 0; k < 4; k++) o->mul[k] = c[k], o->add[k] = 0.0F;
}

// Screen space in pixels (origin the middle, +y up), to clip.
typedef struct Scr { f32 hw, hh; } Scr;
static void pv(const Scr *s, f32 px, f32 py, const f32 c[4]) { vert(px / s->hw, py / s->hh, c); }

static void quad_px(const Scr *s, f32 x0, f32 y0, f32 x1, f32 y1, const f32 c[4])
{
    pv(s, x0, y0, c), pv(s, x1, y0, c), pv(s, x1, y1, c);
    pv(s, x0, y0, c), pv(s, x1, y1, c), pv(s, x0, y1, c);
}

// A disc (a fan of segs triangles): colour c0 at the centre, c1 at the rim.
static void disc(const Scr *s, f32 cx, f32 cy, f32 rx, f32 ry, f32 rot, const f32 c0[4], const f32 c1[4], s32 segs)
{
    for (s32 i = 0; i < segs; i++) {
        const f32 a0 = 2.0F * PI_F * (f32)i / (f32)segs, a1 = 2.0F * PI_F * (f32)(i + 1) / (f32)segs;
        const f32 x0 = cosf(a0 + rot) * rx, y0 = sinf(a0 + rot) * ry, x1 = cosf(a1 + rot) * rx, y1 = sinf(a1 + rot) * ry;
        pv(s, cx, cy, c0), pv(s, cx + x0, cy + y0, c1), pv(s, cx + x1, cy + y1, c1);
    }
}

// A ring between radii r0 (colour c0) and r1 (colour c1).
static void ring(const Scr *s, f32 cx, f32 cy, f32 r0, f32 r1, const f32 c0[4], const f32 c1[4], s32 segs)
{
    for (s32 i = 0; i < segs; i++) {
        const f32 a0 = 2.0F * PI_F * (f32)i / (f32)segs, a1 = 2.0F * PI_F * (f32)(i + 1) / (f32)segs;
        const f32 ca0 = cosf(a0), sa0 = sinf(a0), ca1 = cosf(a1), sa1 = sinf(a1);
        pv(s, cx + ca0 * r0, cy + sa0 * r0, c0), pv(s, cx + ca0 * r1, cy + sa0 * r1, c1), pv(s, cx + ca1 * r1, cy + sa1 * r1, c1);
        pv(s, cx + ca0 * r0, cy + sa0 * r0, c0), pv(s, cx + ca1 * r1, cy + sa1 * r1, c1), pv(s, cx + ca1 * r0, cy + sa1 * r0, c0);
    }
}

// A line from a to b (pixels), width wpx.
static void line_px(const Scr *s, f32 ax, f32 ay, f32 bx, f32 by, f32 wpx, const f32 ca[4], const f32 cb[4])
{
    const f32 dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-3F) return;
    const f32 nx = -dy / l * wpx * 0.5F, ny = dx / l * wpx * 0.5F;
    pv(s, ax + nx, ay + ny, ca), pv(s, ax - nx, ay - ny, ca), pv(s, bx - nx, by - ny, cb);
    pv(s, ax + nx, ay + ny, ca), pv(s, bx - nx, by - ny, cb), pv(s, bx + nx, by + ny, cb);
}

// The scope's mask (a black plate with a round hole), its thin crosshair and ticks; `drop` slides it away down the screen.
static void scope_draw(const Scr *s, f32 weight, f32 drop, f32 T)
{
    const f32 hh = s->hh, hw = s->hw;
    const f32 ease = drop * drop;
    const f32 oy = -ease * hh * 0.5F, rot = ease * 0.5F;   // (the lens falls away from the eye: it swells past the screen, sinking and turning)
    const f32 R = hh * 0.92F * (1.0F + 5.5F * ease);
    const f32 cx = 0.0F, cy = oy;
    const f32 a = weight * (1.0F - 0.6F * ease);
    static const f32 solid[4] = { 0.0F, 0.0F, 0.0F, 1.0F }, clear[4] = { 0.0F, 0.0F, 0.0F, 0.0F };
    const f32 vig[4] = { 0.0F, 0.0F, 0.0F, 0.6F * a };
    const s32 N = 96;
    // the plate: from the hole's edge out past the corners
    const f32 far = sqrtf(hw * hw + hh * hh) * 2.6F + fabsf(oy);
    f32 outer[4] = { 0, 0, 0, a };
    (void)solid;
    // edge darkening just inside the hole (a lens falloff), then the plate
    ring(s, cx, cy, R * 0.70F, R * 1.0F, clear, vig, N);
    flush(TRI2D_ALPHA);
    ring(s, cx, cy, R * 0.995F, far, outer, outer, N);
    flush(TRI2D_ALPHA);
    // a thin bright lens rim
    const f32 rim0[4] = { 0.10F, 0.10F, 0.12F, a }, rim1[4] = { 0.0F, 0.0F, 0.0F, a };
    ring(s, cx, cy, R * 0.985F, R * 1.0F, rim1, rim0, N);
    flush(TRI2D_ALPHA);
    // the crosshair: thin black lines across the whole lens with a gap in the middle, a central dot, mil ticks
    const f32 th = hh * 0.0035F * 1.0F;
    const f32 k[4] = { 0.0F, 0.0F, 0.0F, 0.95F * a };
    const f32 gap = R * 0.035F;
    const f32 cs = cosf(rot), sn = sinf(rot);
    const f32 axs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    for (s32 i = 0; i < 4; i++) {
        const f32 dx = axs[i][0] * cs - axs[i][1] * sn, dy = axs[i][0] * sn + axs[i][1] * cs;
        line_px(s, cx + dx * gap, cy + dy * gap, cx + dx * R * 0.98F, cy + dy * R * 0.98F, th, k, k);
        for (s32 m = 1; m <= 8; m++) {   // mil ticks
            const f32 r = R * 0.11F * (f32)m, tl = (m % 4 == 0) ? R * 0.020F : R * 0.011F;
            const f32 px = -dy, py = dx;
            line_px(s, cx + dx * r + px * tl, cy + dy * r + py * tl, cx + dx * r - px * tl, cy + dy * r - py * tl, th, k, k);
        }
    }
    disc(s, cx, cy, hh * 0.004F, hh * 0.004F, 0.0F, k, k, 12);
    flush(TRI2D_ALPHA);
    (void)T;
}

// The hit marker: four short slashes round the point, popping in then fading (pixels).
static void marker_draw(const Scr *s, f32 cx, f32 cy, f32 size, f32 t)
{
    if (t < 0.0F || t > 0.55F) return;
    const f32 pop = 1.0F + 0.5F * expf(-t * 22.0F), fade = 1.0F - clamp01((t - 0.3F) / 0.25F);
    const f32 c[4] = { 1.0F, 1.0F, 1.0F, fade }, d[4] = { 0.0F, 0.0F, 0.0F, 0.55F * fade };
    const f32 in = size * 0.20F * pop, out = size * 0.48F * pop, wd = size * 0.075F;
    for (s32 i = 0; i < 4; i++) {
        const f32 sx = (i & 1) ? 1.0F : -1.0F, sy = (i & 2) ? 1.0F : -1.0F;
        line_px(s, cx + sx * (in + 1.0F), cy + sy * (in + 1.0F), cx + sx * (out + 1.0F), cy + sy * (out + 1.0F), wd * 1.7F, d, d);
        line_px(s, cx + sx * in, cy + sy * in, cx + sx * out, cy + sy * out, wd, c, c);
    }
    flush(TRI2D_ALPHA);
}

// The explosion at (cx, cy) pixels, `size` the fireball's peak radius (about the screen's half height: it fills the frame), t seconds in. Smoke
// (dark: it reads against the bright backdrop), the fire (alpha, not just additive, so it stays orange on a light ground), a white core, shock
// rings and chunky debris, all a function of t.
static void explosion_draw(const Scr *s, f32 cx, f32 cy, f32 size, f32 t)
{
    if (t < 0.0F) return;
    // the flash over the whole screen
    if (t < 0.45F) {
        const f32 fa = expf(-t * 6.0F) * 0.9F;
        const f32 c[4] = { 1.0F, 0.95F, 0.80F, fa };
        quad_px(s, -s->hw, -s->hh, s->hw, s->hh, c);
        flush(TRI2D_ADD);
    }
    const f32 gr = 1.0F - expf(-t * 12.0F);                          // growth: bursting at once, full size by 0.35 s
    const f32 burn = 1.0F - clamp01((t - 0.9F) / 2.4F);              // the fire's life
    const f32 fsz = size * (1.0F - 0.5F * smooth((t - 1.2F) / 2.2F));   // (it draws in as it cools)
    // smoke: dark lobes that swell and rise round the fire and stay (to the end of the shot)
    for (s32 i = 0; i < 26; i++) {
        const f32 a = rnd(1, (u32)i) * 2.0F * PI_F, r = 0.20F + 0.80F * sqrtf(rnd(2, (u32)i));
        const f32 born = 0.02F + 0.14F * rnd(3, (u32)i), age = t - born;
        if (age < 0.0F) continue;
        const f32 grow = 1.0F - expf(-age * 3.2F), life = 1.0F - clamp01((age - 2.4F) / 2.2F);
        const f32 px = cx + cosf(a) * size * r * (0.5F + 0.8F * grow), py = cy + sinf(a) * size * r * 0.8F * (0.5F + 0.8F * grow) + age * size * 0.16F;
        const f32 rr = size * (0.38F + 0.40F * rnd(4, (u32)i)) * (0.35F + grow);
        const f32 sh = 0.03F + 0.09F * rnd(5, (u32)i);
        const f32 c0[4] = { sh, sh * 0.92F, sh * 0.86F, 0.78F * life }, c1[4] = { sh, sh * 0.92F, sh * 0.86F, 0.0F };
        disc(s, px, py, rr, rr, rnd(6, (u32)i) * 6.0F, c0, c1, 24);
    }
    flush(TRI2D_ALPHA);
    // the fire: orange-red lobes (alpha), then yellow ones inside, then the white core (add)
    for (s32 i = 0; i < 22; i++) {
        const f32 a = rnd(10, (u32)i) * 2.0F * PI_F, r = fsz * 0.62F * sqrtf(rnd(11, (u32)i)) * gr;
        const f32 px = cx + cosf(a) * r, py = cy + sinf(a) * r * 0.88F + t * fsz * 0.07F * rnd(12, (u32)i);
        const f32 rr = fsz * (0.42F + 0.40F * rnd(13, (u32)i)) * (0.25F + gr) * (0.88F + 0.12F * sinf(t * (5.0F + 8.0F * rnd(14, (u32)i))));
        const f32 k = burn * (0.75F + 0.25F * rnd(15, (u32)i));
        const f32 c0[4] = { 1.0F, 0.42F, 0.05F, 0.95F * k }, c1[4] = { 0.85F, 0.12F, 0.02F, 0.0F };
        disc(s, px, py, rr, rr, 0.0F, c0, c1, 28);
    }
    flush(TRI2D_ALPHA);
    for (s32 i = 0; i < 12; i++) {
        const f32 a = rnd(30, (u32)i) * 2.0F * PI_F, r = fsz * 0.40F * sqrtf(rnd(31, (u32)i)) * gr;
        const f32 px = cx + cosf(a) * r, py = cy + sinf(a) * r * 0.88F;
        const f32 rr = fsz * (0.30F + 0.30F * rnd(32, (u32)i)) * (0.2F + gr), k = burn * burn * (0.7F + 0.3F * rnd(33, (u32)i));
        const f32 c0[4] = { 1.0F, 0.88F, 0.35F, 0.9F * k }, c1[4] = { 1.0F, 0.50F, 0.05F, 0.0F };
        disc(s, px, py, rr, rr, 0.0F, c0, c1, 24);
    }
    flush(TRI2D_ALPHA);
    {   // the white-hot core: bright at the start, gone as the fire cools
        const f32 rr = fsz * 0.55F * gr, k = clamp01(1.0F - (t - 0.05F) / 0.7F);
        const f32 c0[4] = { 1.0F, 1.0F, 0.92F, 0.95F * k }, c1[4] = { 1.0F, 0.75F, 0.3F, 0.0F };
        disc(s, cx, cy, rr, rr, 0.0F, c0, c1, 32);
        flush(TRI2D_ADD);
    }
    // the shock rings
    for (s32 i = 0; i < 2; i++) {
        const f32 age = t - 0.01F - 0.07F * (f32)i;
        if (age < 0.0F || age > 1.4F) continue;
        const f32 r = size * (0.25F + 2.6F * (1.0F - expf(-age * 7.0F))) * (1.0F - 0.25F * (f32)i), w = size * (0.10F + 0.14F * age) * (1.0F - 0.3F * (f32)i);
        const f32 fa = (1.0F - clamp01(age / 1.4F)) * 0.9F;
        const f32 c0[4] = { 1.0F, 0.9F, 0.7F, 0.0F }, c1[4] = { 1.0F, 0.97F, 0.9F, fa };
        ring(s, cx, cy, r - w, r, c0, c1, 96);
        ring(s, cx, cy, r, r + w * 0.25F, c1, c0, 96);
    }
    flush(TRI2D_ADD);
    // debris: chunks (dark with a hot edge) and sparks on ballistic paths, flying out past the frame
    for (s32 i = 0; i < 40; i++) {
        const f32 a = rnd(20, (u32)i) * 2.0F * PI_F, sp = size * (0.9F + 2.4F * rnd(21, (u32)i)), g = size * 1.6F;
        const f32 life = 1.6F + 2.2F * rnd(22, (u32)i);
        if (t > life) continue;
        const f32 px = cx + cosf(a) * sp * t * (1.0F - 0.12F * t), py = cy + sinf(a) * sp * t - 0.5F * g * t * t + 0.3F * size * t;
        const f32 fa = 1.0F - clamp01((t - life * 0.6F) / (life * 0.4F));
        const f32 sz = size * (0.035F + 0.06F * rnd(23, (u32)i)), rot = rnd(24, (u32)i) * 6.0F + t * (3.0F + 6.0F * rnd(25, (u32)i));
        const f32 d0[4] = { 0.05F, 0.04F, 0.04F, fa }, d1[4] = { 0.05F, 0.04F, 0.04F, fa };
        disc(s, px, py, sz, sz * 0.75F, rot, d0, d1, 5);
        const f32 h0[4] = { 1.0F, 0.6F, 0.15F, 0.8F * fa }, h1[4] = { 1.0F, 0.3F, 0.05F, 0.0F };
        disc(s, px, py, sz * 1.8F, sz * 1.8F, 0.0F, h0, h1, 10);
    }
    flush(TRI2D_ALPHA);
    for (s32 i = 0; i < 70; i++) {
        const f32 a = rnd(40, (u32)i) * 2.0F * PI_F, sp = size * (1.3F + 3.0F * rnd(41, (u32)i)), g = size * 2.0F;
        const f32 life = 0.8F + 1.8F * rnd(42, (u32)i);
        if (t > life) continue;
        const f32 px = cx + cosf(a) * sp * t * (1.0F - 0.2F * t), py = cy + sinf(a) * sp * t - 0.5F * g * t * t + 0.4F * size * t;
        const f32 vx = cosf(a) * sp, vy = sinf(a) * sp - g * t + 0.4F * size;
        const f32 fa = 1.0F - clamp01(t / life);
        const f32 c0[4] = { 1.0F, 0.75F, 0.3F, fa }, c1[4] = { 1.0F, 0.35F, 0.1F, 0.0F };
        line_px(s, px, py, px - vx * 0.035F, py - vy * 0.035F, size * (0.010F + 0.016F * rnd(43, (u32)i)), c0, c1);
    }
    flush(TRI2D_ADD);
}

// A burst of the secondary kind (the song's beats after the shot): a flash, a fireball, a ring, a puff of smoke and chunks at (cx, cy), t seconds
// after its beat; `size` its peak radius.
// When the bursts after the shot go off (seconds after it): on the song's own onsets between the shot and the end (app_audio_mlg_onsets: found once
// from the decoded PCM; the strongest four at least 0.7 s apart, and not within 0.6 s of the blast), the fixed times (1.15 + 1.1 i) when there
// is no song. Always NBURST times, in order.
static void burst_times(f32 out[NBURST], f32 t_shot, f32 t_end)
{
    f32 ot[16], ow[16];
    const s32 n = app_audio_mlg_onsets(ot, ow, 16);
    s32 got = 0;
    bool used[16] = { false };
    while (got < NBURST) {
        s32 best = -1;
        for (s32 i = 0; i < n; i++) {
            const f32 ts = ot[i] - t_shot;
            if (used[i] || ot[i] < t_shot + 0.6F || ot[i] > t_end - 0.1F) continue;
            bool near = false;
            for (s32 k = 0; k < got; k++)
                if (fabsf(out[k] - ts) < 0.7F) near = true;
            if (!near && (best < 0 || ow[i] > ow[best])) best = i;
        }
        if (best < 0) break;
        used[best] = true;
        out[got++] = ot[best] - t_shot;
    }
    if (getenv("SM_TRICK_DEBUG")) {
        fprintf(stderr, "mlg: bursts: %d onsets found, %d used:", (int)n, (int)got);
        for (s32 i = 0; i < n; i++) fprintf(stderr, " %.2f(%.0f)", (double)ot[i], (double)ow[i]);
        fprintf(stderr, "\n");
    }
    if (got < 2) {   // (no song, or too few: the fixed times)
        for (s32 i = 0; i < NBURST; i++) out[i] = 1.15F + 1.1F * (f32)i;
        return;
    }
    for (s32 i = got; i < NBURST; i++) out[i] = out[got - 1] + 1.1F * (f32)(i - got + 1);   // (a few found: the rest follow the last)
    for (s32 i = 1; i < NBURST; i++)   // (sorted)
        for (s32 k = i; k > 0 && out[k] < out[k - 1]; k--) {
            const f32 x = out[k];
            out[k] = out[k - 1], out[k - 1] = x;
        }
}

static void burst_draw(const Scr *s, f32 cx, f32 cy, f32 size, f32 t, u32 seed)
{
    if (t < 0.0F || t > 2.4F) return;
    const f32 gr = 1.0F - expf(-t * 7.0F);
    if (t < 0.25F) {
        const f32 c[4] = { 1.0F, 0.92F, 0.75F, 0.5F * expf(-t * 12.0F) };
        quad_px(s, -s->hw, -s->hh, s->hw, s->hh, c);
        flush(TRI2D_ADD);
    }
    {   // smoke
        const f32 la = 0.8F * (1.0F - clamp01((t - 0.5F) / 1.9F));
        for (s32 i = 0; i < 7; i++) {
            const f32 a = rnd(seed + 5, (u32)i) * 2.0F * PI_F, r = size * 0.5F * rnd(seed + 6, (u32)i) * gr;
            const f32 rr = size * (0.35F + 0.3F * rnd(seed + 7, (u32)i)) * (0.3F + gr);
            const f32 c0[4] = { 0.06F, 0.05F, 0.05F, la }, c1[4] = { 0.06F, 0.05F, 0.05F, 0.0F };
            disc(s, cx + cosf(a) * r, cy + sinf(a) * r + t * size * 0.18F, rr, rr, 0.0F, c0, c1, 20);
        }
        flush(TRI2D_ALPHA);
    }
    {   // fire
        const f32 k = 1.0F - clamp01((t - 0.15F) / 0.9F);
        for (s32 i = 0; i < 8; i++) {
            const f32 a = rnd(seed + 8, (u32)i) * 2.0F * PI_F, r = size * 0.4F * rnd(seed + 9, (u32)i) * gr;
            const f32 rr = size * (0.4F + 0.35F * rnd(seed + 10, (u32)i)) * (0.25F + gr);
            const f32 c0[4] = { 1.0F, 0.55F, 0.08F, 0.95F * k }, c1[4] = { 0.9F, 0.15F, 0.02F, 0.0F };
            disc(s, cx + cosf(a) * r, cy + sinf(a) * r, rr, rr, 0.0F, c0, c1, 24);
        }
        flush(TRI2D_ALPHA);
        const f32 cc0[4] = { 1.0F, 0.95F, 0.7F, 0.9F * k * k }, cc1[4] = { 1.0F, 0.6F, 0.1F, 0.0F };
        disc(s, cx, cy, size * 0.55F * gr, size * 0.55F * gr, 0.0F, cc0, cc1, 28);
        flush(TRI2D_ADD);
    }
    const f32 r = size * (0.3F + 1.9F * (1.0F - expf(-t * 4.0F))), w = size * 0.12F;
    const f32 rc0[4] = { 1.0F, 0.9F, 0.7F, 0.0F }, rc1[4] = { 1.0F, 1.0F, 0.9F, 0.7F * (1.0F - clamp01(t / 1.4F)) };
    ring(s, cx, cy, r - w, r, rc0, rc1, 64);
    for (s32 i = 0; i < 26; i++) {
        const f32 a = rnd(seed, (u32)i) * 2.0F * PI_F, sp = size * (1.4F + 2.6F * rnd(seed + 1, (u32)i));
        const f32 px = cx + cosf(a) * sp * t, py = cy + sinf(a) * sp * t - 0.5F * size * 3.0F * t * t;
        const f32 fb = 1.0F - clamp01(t / 1.6F);
        const f32 sc0[4] = { 1.0F, 0.8F, 0.35F, fb }, sc1[4] = { 1.0F, 0.4F, 0.1F, 0.0F };
        line_px(s, px, py, px - cosf(a) * sp * 0.05F, py - sinf(a) * sp * 0.05F, size * 0.04F, sc0, sc1);
    }
    flush(TRI2D_ADD);
}


// RUN's speed lines: thin streaks flowing in toward the middle (the world falling away behind the runner as the camera backs off), their place a function of the
// run's distance only. Over the backdrop, behind the runner.
static void speed_lines_draw(const Scr *s, f32 dist, f32 unit)
{
    const f32 rmax = sqrtf(s->hw * s->hw + s->hh * s->hh);
    for (s32 i = 0; i < 46; i++) {
        const f32 ang = rnd(70, (u32)i) * 2.0F * PI_F, rate = 0.6F + 0.9F * rnd(71, (u32)i);
        f32 ph = rnd(72, (u32)i) + dist / (unit * 2.6F) * rate;
        ph -= floorf(ph);   // 0..1: 0 at the rim, 1 at the middle
        const f32 r0 = rmax * (1.05F - 0.88F * ph), len = rmax * (0.10F + 0.16F * rnd(73, (u32)i)) * (1.0F - 0.5F * ph);
        const f32 al = 0.55F * sinf(ph * PI_F) * (0.5F + 0.5F * rnd(74, (u32)i));
        const f32 c0[4] = { 0.95F, 0.97F, 1.0F, 0.0F }, c1[4] = { 0.95F, 0.97F, 1.0F, al };
        const f32 ca = cosf(ang), sa = sinf(ang);
        line_px(s, ca * (r0 + len), sa * (r0 + len), ca * r0, sa * r0, s->hh * (0.004F + 0.006F * rnd(75, (u32)i)), c0, c1);
    }
    flush(TRI2D_ADD);
}

// The take-off's dust and shock ring at the feet (pixels), `size` the fighter's height on screen, t seconds after the jump's leave.
static void dust_draw(const Scr *s, f32 cx, f32 cy, f32 size, f32 t)
{
    if (t < 0.0F || t > 1.1F) return;
    const f32 gr = 1.0F - expf(-t * 8.0F), fade = 1.0F - clamp01(t / 1.0F);
    {   // the ring: a flat ellipse on the floor, thin, bright
        const f32 rx = size * (0.10F + 0.75F * gr), ry = rx * 0.26F, w = size * 0.05F * (1.0F - 0.6F * gr);
        const f32 a0[4] = { 1.0F, 0.95F, 0.85F, 0.0F }, a1[4] = { 1.0F, 0.97F, 0.9F, 0.65F * fade };
        for (s32 i = 0; i < 40; i++) {
            const f32 q0 = 2.0F * PI_F * (f32)i / 40.0F, q1 = 2.0F * PI_F * (f32)(i + 1) / 40.0F;
            const f32 ix0 = cosf(q0) * (rx - w), iy0 = sinf(q0) * (ry - w * 0.26F), ox0 = cosf(q0) * rx, oy0 = sinf(q0) * ry;
            const f32 ix1 = cosf(q1) * (rx - w), iy1 = sinf(q1) * (ry - w * 0.26F), ox1 = cosf(q1) * rx, oy1 = sinf(q1) * ry;
            pv(s, cx + ix0, cy + iy0, a0), pv(s, cx + ox0, cy + oy0, a1), pv(s, cx + ox1, cy + oy1, a1);
            pv(s, cx + ix0, cy + iy0, a0), pv(s, cx + ox1, cy + oy1, a1), pv(s, cx + ix1, cy + iy1, a0);
        }
        flush(TRI2D_ADD);
    }
    for (s32 i = 0; i < 9; i++) {   // the puffs: soft, light, thrown out along the floor and up
        const f32 sd = rnd(80, (u32)i) * 2.0F - 1.0F, up = 0.25F + 0.6F * rnd(81, (u32)i);
        const f32 px = cx + sd * size * (0.15F + 0.65F * gr), py = cy + up * size * 0.25F * gr + size * 0.04F;
        const f32 rr = size * (0.07F + 0.07F * rnd(82, (u32)i)) * (0.4F + gr);
        const f32 c0[4] = { 0.85F, 0.82F, 0.78F, 0.45F * fade }, c1[4] = { 0.85F, 0.82F, 0.78F, 0.0F };
        disc(s, px, py, rr, rr * 0.8F, 0.0F, c0, c1, 14);
    }
    flush(TRI2D_ALPHA);
}

// The stills' letterbox (mlg_stills.c bars): FALL and RUN stay in the slow-motion sequence's frame.
static void bars_draw(f32 frac)
{
    if (!white_up()) return;
    const f32 y = 1.0F - 2.0F * frac;
    static const f32 k[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
    for (s32 b = 0; b < 2; b++) {
        const f32 y0 = b ? -1.0F : y, y1 = b ? -y : 1.0F;
        vert(-1, y0, k), vert(1, y0, k), vert(1, y1, k);
        vert(-1, y0, k), vert(1, y1, k), vert(-1, y1, k);
    }
    flush(TRI2D_ALPHA);
}

// A full-screen flash (additive white-yellow).
static void flash_draw(const Scr *s, f32 a)
{
    if (a <= 0.0F) return;
    const f32 c[4] = { 1.0F, 0.97F, 0.88F, a };
    quad_px(s, -s->hw, -s->hh, s->hw, s->hh, c);
    flush(TRI2D_ADD);
}

// A lens flare star at (cx, cy): the winner's glasses catching the light.
static void glint_draw(const Scr *s, f32 cx, f32 cy, f32 size, f32 k)
{
    if (k <= 0.0F) return;
    const f32 c0[4] = { 1.0F, 1.0F, 1.0F, 0.9F * k }, c1[4] = { 0.8F, 0.9F, 1.0F, 0.0F };
    disc(s, cx, cy, size * 0.5F, size * 0.5F, 0.0F, c0, c1, 16);
    for (s32 i = 0; i < 4; i++) {
        const f32 a = (f32)i * PI_F * 0.5F + 0.2F, L = size * (i % 2 ? 1.3F : 2.2F);
        line_px(s, cx - cosf(a) * L, cy - sinf(a) * L, cx + cosf(a) * L, cy + sinf(a) * L, size * 0.05F, c1, c1);
        const f32 e0[4] = { 1.0F, 1.0F, 1.0F, 0.9F * k }, e1[4] = { 1.0F, 1.0F, 1.0F, 0.0F };
        line_px(s, cx, cy, cx + cosf(a) * L, cy + sinf(a) * L, size * 0.05F, e0, e1);
        line_px(s, cx, cy, cx - cosf(a) * L, cy - sinf(a) * L, size * 0.05F, e0, e1);
    }
    flush(TRI2D_ADD);
}

// ---- the camera's projection (stage units) ----
static bool project(const CameraPersp *cam, f32 aspect, Vec3 p, f32 *sx, f32 *sy, f32 *depth)
{
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(cam, aspect, 1.0F, view, proj, vp);
    const f32 x = vp[0] * p.x + vp[4] * p.y + vp[8] * p.z + vp[12];
    const f32 y = vp[1] * p.x + vp[5] * p.y + vp[9] * p.z + vp[13];
    const f32 w = vp[3] * p.x + vp[7] * p.y + vp[11] * p.z + vp[15];
    if (w <= 1e-4F) return false;
    *sx = x / w, *sy = y / w, *depth = w;
    return true;
}

// ---- the frame ----
static f32 stage_scale_of(const World *w)
{
    const MatchAssets *as = world_assets(w);
    const GameModule *g = as && as->stage_game ? as->games[as->stage_game] : NULL;
    return g ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
}

static bool trick_ready(const MlgShotCtx *c)
{
    if (G.ok && G.match == c->s->st.match_count) return true;
    if (G.bad && G.match == c->s->st.match_count) return false;
    actor_free();
    G.match = c->s->st.match_count;
    const bool ok = actor_build(c->s, c->world);
    if (!ok) {
        const u32 m = G.match;
        actor_free();
        G.bad = true, G.match = m;
        fprintf(stderr, "mlg: the trickshot's actors couldn't be built; the placeholder shows\n");
    }
    return ok;
}

// In the shots before FALL: the actors built (their dry run costs a few frames) and the backdrop made, so FALL's first frame has both.
void mlg_trick_prewarm(const MlgShotCtx *c)
{
    if (!trick_ready(c)) return;
    const SessionTheme *sst = party_theme(&c->s->st, c->s->content);
    const char *bdid = sst && sst->bg < THEME_BG_COUNT ? themebd_id(kThemeBgNames[sst->bg]) : NULL;
    if (bdid) themebd_prepare(bdid);
}

static void trick_pre(const MlgShotCtx *c)
{
    if (!trick_ready(c)) return;
    const f32 T = c->cine.song;
    const f32 st = sim_time(T);
    const s32 k = (s32)floorf(st);
    actor_to(k);
}

static void trick_release(void) { actor_free(); }

// ---- the stage's silhouette, clipped (stagemod.c's look: a near-black slab with a bright rim and a faint glow on each floor's upper edge) ----
// stagemod_silhouette_draw drops a quad with a corner behind the camera, which a camera standing in front of a long stage always has;
// this one clips the polygon against the near plane. ref: app/stagemod.c stagemod_silhouette_draw.
typedef struct SilV { f32 x, y, w; f32 c[4]; } SilV;

static void sil_poly(const f32 *m, f32 sc, const Vec2 p[4], const f32 col[4][4])
{
    SilV in[4], out[6];
    for (s32 i = 0; i < 4; i++) {
        const f32 x = p[i].x * sc, y = p[i].y * sc;
        in[i].w = m[3] * x + m[7] * y + m[15];
        in[i].x = m[0] * x + m[4] * y + m[12], in[i].y = m[1] * x + m[5] * y + m[13];
        memcpy(in[i].c, col[i], sizeof in[i].c);
    }
    const f32 eps = 0.05F;   // (clip units of the near plane: the matrices' w is the distance along the view)
    s32 n = 0;
    for (s32 i = 0; i < 4; i++) {
        const SilV *a = &in[i], *b = &in[(i + 1) & 3];
        const bool ia = a->w > eps, ib = b->w > eps;
        if (ia) out[n++] = *a;
        if (ia != ib) {
            const f32 k = (eps - a->w) / (b->w - a->w);
            SilV q;
            q.x = a->x + (b->x - a->x) * k, q.y = a->y + (b->y - a->y) * k, q.w = eps;
            for (s32 j = 0; j < 4; j++) q.c[j] = a->c[j] + (b->c[j] - a->c[j]) * k;
            out[n++] = q;
        }
    }
    for (s32 i = 1; i + 1 < n; i++) {
        const SilV *tri[3] = { &out[0], &out[i], &out[i + 1] };
        for (s32 j = 0; j < 3; j++) vert(tri[j]->x / tri[j]->w, tri[j]->y / tri[j]->w, tri[j]->c);
    }
}

static f32 sil_below(const Stage *st, f32 x, f32 ytop)
{
    f32 best = -1e30F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_CEIL || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            const Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            const f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
            if (x < x0 - 0.01F || x > x1 + 0.01F || x1 - x0 < 1e-4F) continue;
            const f32 y = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
            if (y < ytop - 0.01F && y > best) best = y;
        }
    }
    return best;
}

// The silhouette for view-projection `m` (canonical units; the stage's units times sc).
static void sil_draw(const World *w, f32 sc, const f32 *m)
{
    const Stage *st = world_stage(w);
    if (!st) return;
    const f32 bw = st->bounds.right - st->bounds.left, span = bw > 1.0F ? bw : 100.0F;
    const f32 rim = span * 0.0048F, glow = span * 0.016F, plat = span * 0.013F, deep = span * 0.07F;
    static const f32 fill[4] = { 0.012F, 0.010F, 0.018F, 1.0F };
    static const f32 rimc[4] = { 0.92F, 0.98F, 1.0F, 1.0F }, rimlo[4] = { 0.55F, 0.80F, 1.0F, 1.0F };
    static const f32 glow0[4] = { 0.75F, 0.95F, 1.0F, 0.0F }, glow1[4] = { 0.75F, 0.95F, 1.0F, 0.30F };
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR || stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            if (a.x > b.x) {
                const Vec2 tmp = a;
                a = b, b = tmp;
            }
            if (b.x - a.x < 1e-4F) continue;
            const bool pass = (stage_line_flags(st, l, i) & SM_SURF_PASS) != 0;
            f32 ba = a.y - (pass ? plat : deep), bb = b.y - (pass ? plat : deep);
            if (!pass) {
                const f32 ca = sil_below(st, a.x + 0.02F, a.y), cb = sil_below(st, b.x - 0.02F, b.y);
                if (ca > -1e29F) ba = ca;
                if (cb > -1e29F) bb = cb;
                if (ca > -1e29F && cb < -1e29F) bb = b.y - (a.y - ca);
                if (cb > -1e29F && ca < -1e29F) ba = a.y - (b.y - cb);
            }
            const Vec2 q1[4] = { a, b, { b.x, bb }, { a.x, ba } };
            const f32 c1[4][4] = { { fill[0], fill[1], fill[2], 1 }, { fill[0], fill[1], fill[2], 1 }, { fill[0], fill[1], fill[2], 1 }, { fill[0], fill[1], fill[2], 1 } };
            sil_poly(m, sc, q1, c1);
            const Vec2 q2[4] = { { a.x, a.y + glow }, { b.x, b.y + glow }, b, a };
            const f32 c2[4][4] = { { glow0[0], glow0[1], glow0[2], glow0[3] }, { glow0[0], glow0[1], glow0[2], glow0[3] },
                                   { glow1[0], glow1[1], glow1[2], glow1[3] }, { glow1[0], glow1[1], glow1[2], glow1[3] } };
            sil_poly(m, sc, q2, c2);
            const Vec2 q3[4] = { a, b, { b.x, b.y - rim }, { a.x, a.y - rim } };
            const f32 c3[4][4] = { { rimc[0], rimc[1], rimc[2], 1 }, { rimc[0], rimc[1], rimc[2], 1 }, { rimlo[0], rimlo[1], rimlo[2], 1 }, { rimlo[0], rimlo[1], rimlo[2], 1 } };
            sil_poly(m, sc, q3, c3);
        }
    }
    flush(TRI2D_ALPHA);
}

// The stage's own plane and copies at other depths, so a camera turned from it has a corridor to spin past.
static void slabs(const World *w, f32 sc, const CameraPersp *cam, f32 aspect, f32 hw, bool corridor)
{
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(cam, aspect, sc, view, proj, vp);
    if (!corridor) {
        sil_draw(w, sc, vp);
        return;
    }
    enum { NZ = 9 };
    f32 zs[NZ];
    for (s32 i = 0; i < NZ; i++) zs[i] = ((f32)i - 4.0F) * hw * 7.0F;
    s32 order[NZ];
    for (s32 i = 0; i < NZ; i++) order[i] = i;
    for (s32 i = 0; i < NZ; i++)
        for (s32 j = i + 1; j < NZ; j++)
            if (fabsf(zs[order[j]] - cam->eye.z) > fabsf(zs[order[i]] - cam->eye.z)) {
                const s32 t = order[i];
                order[i] = order[j], order[j] = t;
            }
    for (s32 n = 0; n < NZ; n++) {
        const f32 z = zs[order[n]] * sc;
        f32 m[16];
        memcpy(m, vp, sizeof m);
        m[12] = vp[12] + z * vp[8], m[13] = vp[13] + z * vp[9], m[15] = vp[15] + z * vp[11];
        sil_draw(w, sc, m);
    }
}

// The backdrop's camera for a view: the turn from the front (the victims' direction), the lens, and the exposure's sweep (the yaw a half
// frame covers, from the same script a hundred and twentieth of a second earlier).
static f32 wrap_pi(f32 x)
{
    while (x > PI_F) x -= 2.0F * PI_F;
    while (x < -PI_F) x += 2.0F * PI_F;
    return x;
}
static f32 yaw_of(const CameraPersp *c) { return atan2f(c->at.z - c->eye.z, c->at.x - c->eye.x); }
static MlgSky sky_of(const View *v, const View *vp)
{
    const Vec3 d = vnorm(vsub(v->cam.at, v->cam.eye));
    MlgSky k;
    k.yaw = wrap_pi(yaw_of(&v->cam) - v->front_yaw);
    k.pitch = asinf(d.y) - v->front_pitch;
    k.roll = v->roll * PI_F / 180.0F;
    k.fov_deg = v->cam.fovy_deg;
    k.span = fabsf(wrap_pi(yaw_of(&v->cam) - yaw_of(&vp->cam)));
    k.rise = v->rise;
    k.rain_t = v->rain_t;
    return k;
}

static bool trick_draw(const MlgShotCtx *c)
{
    if (!trick_ready(c) || !c->w || !c->h) return false;
    Trick *t = &G;
    const FSession *s = c->s;
    const f32 T = c->cine.song;
    const f32 st = sim_time(T);
    const f32 a = st - floorf(st);
    View v;
    const f32 aspect = c->aspect;
    s_aspect = aspect, s_alpha = a;
    view_at(T, a, &v);
    if (getenv("SM_TRICK_DEBUG")) { const TPose dp = pose_at(a); f32 fsx = 0, fsy = 0, fsd = 0, csx = 0, csy = 0, csd = 0; project(&v.cam, aspect, dp.wpos, &fsx, &fsy, &fsd); project(&v.cam, aspect, (Vec3){ t->xl, t->yf, 0.0F }, &csx, &csy, &csd); fprintf(stderr, "mlg: feet T %.4f y %.1f%% x %.1f%% corner %.1f%% %.1f%%\n", (double)T, (double)((fsy * 0.5F + 0.5F) * 100.0F), (double)((fsx * 0.5F + 0.5F) * 100.0F), (double)((csx * 0.5F + 0.5F) * 100.0F), (double)((csy * 0.5F + 0.5F) * 100.0F)); { const Vec3 fwd = vnorm(vsub(v.cam.at, v.cam.eye)), tov = vnorm(vsub(v.vcentre, v.cam.eye)); const f32 dt = fwd.x * tov.x + fwd.y * tov.y + fwd.z * tov.z; fprintf(stderr, "mlg: aim T %.4f off %.2f deg\n", (double)T, (double)(acosf(dt > 1.0F ? 1.0F : dt) * 180.0F / PI_F)); } fprintf(stderr, "mlg: T %.2f eye %.1f %.1f %.1f at %.1f %.1f %.1f | winner %.3f %.3f | v0 %.1f %.1f %.1f | hide w%d v%d alpha %.2f fov %.1f\n", (double)T, (double)v.cam.eye.x, (double)v.cam.eye.y, (double)v.cam.eye.z, (double)v.cam.at.x, (double)v.cam.at.y, (double)v.cam.at.z, (double)dp.wc.x, (double)dp.wc.y, (double)dp.vc[0].x, (double)dp.vc[0].y, (double)dp.vc[0].z, v.hide_winner, v.hide_victims, (double)v.walpha, (double)v.cam.fovy_deg); }
    const World *wd = &t->sim->world, *pw = &t->prev->world;
    const f32 sc = stage_scale_of(wd);

    // the grade: the stills' own, carried on through every shot to the noscope (the same look and strength: no jump at any cut; a cut's flash and
    // chromatic split come on FALL's and RUN's); at the shot the colour is back
    PostGrade g = { 0 };
    PostGradeX gx = POSTGRADE_X_IDENTITY;
    if (v.graded && !getenv("SM_TRICK_NOGRADE")) {
        const f32 ck = v.cut_tk, sp = 1.0F - clamp01(ck / 9.0F);
        mlg_stills_grade(aspect, ck < 1.0F ? 0.85F : ck < 2.0F ? 0.40F : 0.0F, 0.020F * sp * sp, &g, &gx);
    }
    postfx_set_grade(g.on ? &g : NULL), postfx_set_grade_x(g.on ? &gx : NULL);
    const bool pre = postfx_grade_on() && postfx_scene_begin(c->w, c->h, 0.055F, 0.06F, 0.085F);

    // the theme's background (the set stage's), then the stage's silhouette
    const SessionTheme *sst = party_theme(&s->st, s->content);
    const char *bdid = sst && sst->bg < THEME_BG_COUNT ? themebd_id(kThemeBgNames[sst->bg]) : NULL;
    if (getenv("SM_TRICK_FOV")) v.cam.fovy_deg = (f32)atof(getenv("SM_TRICK_FOV")), v.scope = 0.0F;
    CameraPersp cam = v.cam;
    if (v.roll != 0.0F) {   // (the rumble's roll: the camera's up tilted toward its right)
        const Vec3 f = vnorm(vsub(cam.at, cam.eye)), r = vnorm((Vec3){ -f.z, 0.0F, f.x });
        const f32 rr = v.roll * PI_F / 180.0F;
        cam.up = vadd(vmul((Vec3){ 0.0F, 1.0F, 0.0F }, cosf(rr)), vmul(r, sinf(rr)));
    }
    // the blast's place on the screen (pixels, y up) and what it does to the backdrop's pictures: it blows them outward
    const Scr sc2 = { (f32)c->w * 0.5F, (f32)c->h * 0.5F };
    const f32 tN = t_of(MLG_NOSCOPE);
    const f32 ts = T - tN;
    f32 mkx = 0.0F, mky = 0.0F, blx = -0.30F * sc2.hw, bly = 0.10F * sc2.hh;
    bool mk_ok = false;
    if (T >= tN) {
        f32 bx, by, bd;
        if (project(&cam, aspect, v.vcentre, &bx, &by, &bd)) {
            mkx = bx * sc2.hw, mky = by * sc2.hh, mk_ok = true;
            const f32 w8 = ts >= NS_CUT_BACK ? 1.0F : 0.0F;   // (on the victims while the scope holds, then at the left of the frame: the camera has gone round to the winner)
            blx = lerpf(mkx, blx, w8), bly = lerpf(mky, bly, w8);
        }
    }
    if (bdid || (sst && sst->bg == THEME_BG_IMAGE)) {
        View vp;
        view_at(T - 1.0F / 120.0F, a, &vp);
        MlgSky sk = sky_of(&v, &vp);
        if (T >= tN) {   // the first blast and the bursts after it, each a pulse that pushes the pictures away
            f32 pu = 0.0F;
            f32 ta[1 + NBURST] = { NS_BLAST_AT };
            burst_times(ta + 1, tN, t_of(MLG_RETURN));
            for (s32 i = 0; i < 1 + NBURST; i++) {
                const f32 x = ts - ta[i];
                if (x > 0.0F) pu += (i ? 0.55F : 1.0F) * (1.0F - expf(-x * 9.0F)) * expf(-x * 1.5F);
            }
            sk.push = pu, sk.blast_x = blx / sc2.hh, sk.blast_y = bly / sc2.hh;
        }
        backdrop_mlg_set_sky(&sk);
        themeview_backdrop(NULL, sst, (f64)T, c->w, c->h);   // (a coded backdrop, or the theme's picture: themeview.h)
        backdrop_mlg_set_sky(NULL);
    }
    if (T >= tN) {   // the blast and its bursts: behind the bodies, over the backdrop
        const f32 hpx = (f32)c->h, size = hpx * 0.5F * 1.15F;
        explosion_draw(&sc2, blx, bly, size, ts - NS_BLAST_AT);
        // the second bursts on the song's accents after the shot (about every 1.1 s), round the blast, some at the far side
        f32 tbs[NBURST];
        burst_times(tbs, tN, t_of(MLG_RETURN));
        for (s32 i = 0; i < NBURST; i++) {
            const f32 tb = tbs[i];
            const f32 ang = rnd(40, (u32)i) * 2.0F * PI_F, rr = size * (0.45F + 0.75F * rnd(41, (u32)i));
            burst_draw(&sc2, blx + cosf(ang) * rr * 1.15F, bly + sinf(ang) * rr * 0.7F, size * 0.55F, ts - tb, 50u + (u32)i * 2u);
        }
    }
    if (v.stage) slabs(wd, sc, &cam, aspect, t->hw, false);
    if (T < t_of(MLG_RUNUP) && T >= t_of(MLG_RUN)) speed_lines_draw(&sc2, v.dist, t->hw);

    // the fighters: each actor in a pass of its own, the others parked (dormant), the camera shifted so that where the sim has the actor
    // is where the shot wants it (a game's pose matrices carry the place they were made at)
    models_set_hdr(pre && postfx_hdr_active());
    models_set_stage_hidden(c->models, true);   // (the silhouette is the stage)
    mesh_set_suppress(true);   // (the scene's draws start with the stage suppressed, as the stills' do; the fighters lift it; reset after the pass)
    enum { MAXACT = MAXV + 1 };
    for (s32 who = -1; who < t->nv; who++) {
        if (who < 0 ? v.hide_winner : v.hide_victims) continue;
        const s32 me = who < 0 ? t->ent_w : t->ent_v[who];
        EntityKind kc[SM_MAX_ENTITIES], kp[SM_MAX_ENTITIES];
        const s32 ne = t->sim->world.nentities;
        for (s32 i = 0; i < ne; i++) {
            kc[i] = t->sim->world.entities[i].kind, kp[i] = t->prev->world.entities[i].kind;
            if (i != me && kc[i] == SM_KIND_FIGHTER) t->sim->world.entities[i].kind = SM_KIND_DORMANT, t->prev->world.entities[i].kind = SM_KIND_DORMANT;
        }
        const Vec3 sh = actor_shift(t, who < 0, who < 0 ? 0 : who, a);
        CameraPersp cm = cam;
        cm.eye = vadd(cm.eye, sh), cm.at = vadd(cm.at, sh);
        models_set_view_alpha(who < 0 ? v.walpha : 1.0F);
        models_draw_scene_world(c->models, s, wd, pw, a, &cm, aspect, c->w, c->h, 0);
        models_set_view_alpha(1.0F);
        for (s32 i = 0; i < ne; i++) t->sim->world.entities[i].kind = kc[i], t->prev->world.entities[i].kind = kp[i];
        (void)MAXACT;
    }
    models_set_stage_hidden(c->models, false);
    mesh_set_suppress(false);
    models_set_hdr(false);
    if (T >= t_of(MLG_RUNUP) && T < t_of(MLG_SPIN) && T >= t_takeoff(t)) {   // the take-off's dust and ring at the feet
        f32 fx, fy, fd, hx, hy, hd;
        const Vec3 foot = { t->x_to, t->y_floor, 0.0F }, head = { t->x_to, t->y_floor + 0.5F * t->ru_V, 0.0F };
        if (project(&cam, aspect, foot, &fx, &fy, &fd) && project(&cam, aspect, head, &hx, &hy, &hd))
            dust_draw(&sc2, fx * sc2.hw, fy * sc2.hh, fabsf(hy - fy) * sc2.hh, T - t_takeoff(t));
    }
    if (pre) postfx_scene_end(c->w, c->h);
    postfx_set_grade(NULL), postfx_set_grade_x(NULL);
    if (v.bars) bars_draw(0.075F);

    // ---- over the picture ----
    if (T >= tN) {
        const f32 hpx = (f32)c->h;
        if (mk_ok) marker_draw(&sc2, mkx, mky, hpx * 0.14F, ts);
        flash_draw(&sc2, ts < 0.14F ? 0.95F * (1.0F - ts / 0.14F) : 0.0F);   // (the shot's own: the colour comes back in it)
        if (ts >= NS_CUT_BACK && ts < NS_CUT_BACK + 0.12F) flash_draw(&sc2, 0.45F * (1.0F - (ts - NS_CUT_BACK) / 0.12F));
        // the winner's glasses catching the light on the beats
        const Vec3 wh = pose_at(a).weye;
        f32 gx, gy, gd;
        if (!v.hide_winner && project(&cam, aspect, wh, &gx, &gy, &gd)) {
            f32 k = 0.0F;
            for (s32 i = 0; i < 5; i++) {
                const f32 d = ts - (1.6F + 1.1F * (f32)i);
                if (d > 0.0F && d < 0.5F) k = fmaxf(k, expf(-d * 7.0F));
            }
            glint_draw(&sc2, gx * sc2.hw, gy * sc2.hh, hpx * 0.09F * v.walpha, k * v.walpha);
        }
    }
    if (v.scope > 0.0F) scope_draw(&sc2, v.scope, v.drop, T);
    return true;
}

const MlgShotModule mlg_trick_module = { "trick", trick_pre, trick_draw, trick_release };
