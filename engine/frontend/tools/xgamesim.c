// xgamesim — mixed-game matches through the Sim API, headless (research/crossgame.md §7): fighters of
// SSB64, Melee, Brawl, Smash 4 and Ultimate on a stage of any of them (M7a, M7b), for the invariants no
// emulator can trace.
//
//   xgamesim [GAMEDATA_USAGE] [--stage GAME:NAME] [--p GAME:FIGHTER]... [--ticks N] [--seed S]
//            [--inputs script|random|ledge] [--fuzz NSEEDS] [--symmetry] [--kb-check] [--hitlag victim|longer]
//            [--trump release|exclusive] [--size home|normalised] [--trace-out FILE] [harness options]
//
// A match: each --p is a port in order (default melee:fox, brawl:metaknight), on the stage GAME:NAME
// (default melee:last, Final Destination; ssb64 stages by ground name: pupupu, castle, ...; brawl by
// disc name, sm4sh End_f / BattleField_f, ultimate fd), stock rules on (4 stocks). Inputs per port per tick come from a
// fixed fighting script (approach, jab, tilts, smashes, aerials, shield, jumps, a dash away) or, with
// --inputs random, a seeded stream of held stick positions and button presses. Each tick writes one
// JSON line (every fighter: port, game, state, position, percent, hitlag, situation, stocks; the tick's
// hit events), the harness's trace record, so --rollback-fuzz / --snapshot-test judge it.
// Checks, every tick (a failure prints and makes the exit status nonzero):
//   - positions, velocities and percent finite; percent in [0, 999] + a hit;
//   - no cross-game writes: past the end of each fighter's own extension block (SSB64Ext ... UltExt)
//     its game_ext holds a canary that no step may change;
//   - no fighter frozen: hitlag under 60 frames, and no fighter in one state for more than 20 s while
//     in hitlag or hitstun;
//   - the hit log never overflows.
// --fuzz N runs N matches with random inputs (seeds seed..seed+N-1), each for --ticks, and reports.
// --symmetry runs the match, then again with the ports swapped and every stick mirrored, and checks
// the second is the first's mirror image with the fighters' entity order swapped (Final Destination
// is symmetric, its spawn points too).
// --inputs ride (research/crossgame.md §17): every fighter makes for the stage's moving floors and rides them. The ride
// checks run in every mode and only report (a "ride" line per fighter): grounded on a floor that isn't there, or off its
// floor's surface; while standing idle, moved otherwise than the point of the floor under it; a held ledge that moved
// without its holder; a moving floor that went through an airborne fighter; the KOs. --stocks N (4) keeps a long run
// going (99 for a whole Poke Floats course). XG_VERBOSE=1 prints the first misses (and Kongo Jungle's logs and planks).
// --dump-stage: print the stage as every game of the match sees it (lines with each polyline's vertices, surface,
// material and game flags; points; blast, camera and bounds) and exit (tools/dev/smdev.py stage, docs/PORTING.md).
// --stun (xgamesim_stun.c): when a hit fighter can act again, and with what, same-game and cross-game; --stun --check is ctest xgame_stun.
// --bounce (xgamesim_bounce.c): projectiles that meet the ground, on each game's stages against their own; --bounce --check is ctest xgame_bounce.
// --throw (xgamesim_throw.c): a grab, a pummel and each throw, every game grabbing every game, and the held fighter's states and
// motions; --throw --check is ctest xgame_throw.
// --kb-check: every cross-game hit's knockback against the victim game's own formula applied to the
// hit's XHit (its percent before the hit), computed here apart from the game's Resolve.
// --inputs grab / proj (M7c): each fighter walks in and grabs, pummels, throws, and mashes when held; or one
// shoots its neutral special from a distance while the other reflects and shields (they swap every 900
// ticks). --grab-priority sets xgame.grab_priority. The holds across games are checked every tick: both
// sides fighters, the held one within 40 units of its holder, no hold past 1500 ticks; and counted with the
// throws, pummels and the articles' hits, shield contacts, reflects and clanks across games.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_damage.h"
#include "brawl_fighters.h"
#include "brawl_hit.h"
#include "brawl_game.h"
#include "gamedata.h"
#include "fsession.h"
#include "library.h"
#include "manifest.h"
#include "picks.h"
#include "sm_path.h"
#include "melee_game.h"
#include "melee_ground.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#undef ATTR
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hit.h"
#include "sm_harness.h"
#include "xgamesim_hits.h"

#define MAXP 4
// ticks by a ledge caught before, since its last catch, that it should have been caught again in: twice the near window's missed passes
// seen on SSB64's own stages (37 ticks, Samus on Dream Land: the window is wider than some fighters' catch boxes)
#define REGRAB_MIN 75
#define REGRAB_LOCK 45   // ticks after leaving a ledge not counted: every game's regrab wait is shorter (SSB64's 30, FTCOMMON_CLIFF_CATCH_WAIT)
#define MAXP_ARGS 5   // --p given: a match takes MAXP, the standing check one per game

typedef struct Opts {
    const char *stage;
    s32 stage_game, stage_idx;
    u8 trump_rule, size_rule;
    s32 np;
    s32 game[MAXP_ARGS];   // SmGame
    s32 kind[MAXP_ARGS];
    char name[MAXP_ARGS][32];
    long ticks;
    u32 seed;
    bool random;
    bool ledge;           // --inputs ledge: every fighter goes for the stage's right ledge
    bool ledgefight;      // --inputs ledgefight: one goes for a ledge (each side in turn) and leaves it every way, the other guards it
    bool grab;            // --inputs grab: grabs, pummels, throws and mashing (M7c)
    bool proj;            // --inputs proj: neutral specials from a distance, reflectors and shields (M7c)
    bool trade;           // --inputs trade: one grabs while the other attacks up close (grab against hit, M7c)
    bool ride;            // --inputs ride: stand on the stage's floors, a jump now and then, back to a floor when off one
    u8 grab_rule;         // --grab-priority: SM_XG_GRAB_*
    u8 hitlag_rule;
    bool kb_check;
    const char *trace_out;
    s32 stocks;           // --stocks N (4)
    u8 tiebreak;          // --tiebreak random SEED (the harness option): the checked passes' rule too, as normal play's (css.c)
    u32 tiebreak_seed;
} Opts;

typedef struct Run {
    const Opts *o;
    Sim *sim;
    u32 seed;
    bool mirror;          // sticks mirrored (the symmetry run)
    s32 port_of[MAXP];    // slot -> port (the symmetry run swaps them)
    int fails;
    long hits, xhits, kos, overflows, kb_checked, kb_bad, lag_same, lag_diff;
    f32 kb_worst;
    s32 same_state[SM_MAX_ENTITIES];
    s32 last_state[SM_MAX_ENTITIES];
    // movement on the stage, per port: ticks grounded on a platform (above the main floor), jumps
    // (ground to air going up), drops (a platform left going down), landings, ledge catches, ticks held
    long plat[MAXP], jumps[MAXP], drops[MAXP], lands[MAXP], catches[MAXP], ledge[MAXP];
    u8 was_ground[SM_MAX_ENTITIES], was_ledge[SM_MAX_ENTITIES];
    s32 prev_hl[SM_MAX_ENTITIES], prev_hf[SM_MAX_ENTITIES];   // last tick's ledge (key, facing), -1 none
    long trumps;          // a ledge that changed hands between two games' fighters on one tick
    // the ledges held, per port and side (0 left end, 1 right end), and a hold reported away from its ledge (ticks in a row)
    long catch_side[MAXP][2];
    long near[MAXP][2];   // ticks falling by that side's outer ledge, facing it, free in the air (could have caught it)
    // the regrab (XG-64KIRBY): the same ticks since that side was last caught, once it has been, not counting the REGRAB_LOCK ticks after
    // the fighter left a ledge (each game's own regrab wait: SSB64's 30); the state it left the last ledge in and when
    long near_since[MAXP][2];
    long left_t[MAXP];
    s32 left_state[MAXP];
    u8 left_air[MAXP], regrab_bad[MAXP][2];
    s32 afar[SM_MAX_ENTITIES];
    long stale;           // holds reported away from their ledge (an occupancy never let go: XG-LEDGE)
    // grabs and projectiles across games (M7c): grabs made, throws, pummels, the longest hold; articles'
    // hits, shield contacts, reflects and clanks on (or with) another game's
    long grabs, throws, pummels, hold_max, cur_hold[SM_MAX_ENTITIES];
    long proj_hits, proj_shields, proj_reflects, proj_clanks;
    long whiffs, deferred, trade_ticks;
    u32 serial[SM_MAX_ENTITIES];   // each slot's Link.serial when its canary was put   // xgame.grab_priority: grabs a same-frame hit made whiff, hits kept (BOTH),
                                          // ticks a grab across games and its victim's hit on the grabber both happened
    f32 was_y[SM_MAX_ENTITIES];
    // the ride checks (every mode; report only, ride_check): per port, ticks grounded, grounded on a line that isn't
    // there, grounded away from its floor's surface (the worst distance), the idle ticks whose move was checked against
    // their floor's (the worst error and the misses), the KOs and the ticks of the first few
    long g_ticks[MAXP], g_absent[MAXP], g_off[MAXP], c_ticks[MAXP], c_bad[MAXP], ko_n[MAXP], ko_tick[MAXP][4];
    f32 g_off_max[MAXP], c_max[MAXP];
    s32 idle_for[SM_MAX_ENTITIES], line_was[SM_MAX_ENTITIES];
    // a held ledge that moves (its object moved this tick): the holder keeps its place relative to the ledge's point (past
    // the catch: 40 ticks held; a climb or a jump off it still counts)
    long l_ticks[MAXP], l_bad[MAXP], tunnels[MAXP];
    f32 l_max[MAXP];
    s32 held_for[SM_MAX_ENTITIES], held_line[SM_MAX_ENTITIES];
    Vec2 held_off[SM_MAX_ENTITIES];
    u8 seen[SM_MAX_ENTITIES];
    f32 takeoff[SM_MAX_ENTITIES];   // y where it left the ground, while that's being judged (NAN: not)
    FILE *trace;
} Run;

static u32 ext_size(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return (u32)sizeof(SSB64Ext);
    case SM_GAME_MELEE: return (u32)sizeof(MeleeExt);
    case SM_GAME_BRAWL: return (u32)sizeof(BrawlExt);
    case SM_GAME_SM4SH: return (u32)sizeof(Sm4shExt);
    case SM_GAME_ULTIMATE: return (u32)sizeof(UltExt);
    default: return 3072u;
    }
}

// A state a fighter may hold for good (standing, crouching): not "stuck".
static bool idle_state(const Entity *e)
{
    s32 s = e->sm.id;
    switch (e->game) {
    case SM_GAME_SSB64: return s == SSB64_ST_WAIT || s == SSB64_ST_SQUATWAIT;
    case SM_GAME_MELEE: return s == 14 || s == 40;
    case SM_GAME_BRAWL: return s == 0;
    case SM_GAME_SM4SH: return s == S4ST_WAIT || s == S4ST_SQUAT_WAIT;
    case SM_GAME_ULTIMATE: return s == UST_WAIT || s == UST_SQUAT_WAIT;
    default: return true;
    }
}

// A fighter's hitlag left in the boundary's convention (XgRules.hitlag_left), 0 when not frozen.
static s32 hitlag_left(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    s32 h = g && g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, e) : e->fighter.hitlag;
    return h > 1 ? h : 0;
}

// A fighter's scale to canonical units in this match (positions compared across games).
static f32 scale_of(const World *w, const Entity *e) { return sm_game_scale(world_assets(w), e->game, w->rules.xg_size); }
#define CANARY 0xA5u

static void fail(Run *r, const char *fmt, long t, s32 i, double v)
{
    if (r->fails++ < 20) {
        fprintf(stderr, "xgamesim: tick %ld entity %d: ", t, i);
        fprintf(stderr, fmt, v);
        fputc('\n', stderr);
    }
}

// --- inputs --------------------------------------------------------------------------------------------

static u32 hash3(u32 a, u32 b, u32 c)
{
    u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

// A fixed fight: walk toward the other fighter, then a cycle of attacks, shields and jumps. `dir` is
// +1 when the other is to the right (read from the World, so it follows positions: rollback-safe as it
// is a function of the state).
static SmPad script_pad(long t, s32 slot, s32 dir)
{
    SmPad p = { 0 };
    long c = (t + slot * 37) % 240;
    if (c < 40) p.sx = (s8)(dir * 100);                    // approach
    else if (c < 44) p.buttons = SM_PAD_A;                 // jab
    else if (c < 60) { }
    else if (c < 64) { p.sx = (s8)(dir * 70); p.buttons = SM_PAD_A; }   // forward tilt
    else if (c < 80) { }
    else if (c < 84) p.cx = (s8)(dir * 127);               // forward smash
    else if (c < 110) { }
    else if (c < 140) p.r = 255, p.buttons = SM_PAD_R;     // shield
    else if (c < 144) p.buttons = SM_PAD_X;                // jump
    else if (c < 150) { }
    else if (c < 154) { p.sx = (s8)(dir * 100); p.buttons = SM_PAD_A; }   // forward air
    else if (c < 175) { }
    else if (c < 179) p.cy = 127;                          // up smash
    else if (c < 200) { }
    else if (c < 204) { p.sy = -100; p.buttons = SM_PAD_A; }            // down tilt
    else if (c < 220) { }
    else p.sx = (s8)(-dir * 100);                          // back off
    return p;
}

static SmPad random_pad(u32 seed, long t, s32 slot)
{
    // a held input for 4..19 ticks at a time, sometimes a button tap on its first tick
    u32 seg = 0;
    long start = 0;
    for (long k = 0;; k++) {
        u32 len = 4 + hash3(seed, (u32)slot, (u32)k * 2u) % 16u;
        if (start + (long)len > t) {
            seg = (u32)k;
            break;
        }
        start += len;
    }
    u32 h = hash3(seed, (u32)slot, seg * 2u + 1u);
    SmPad p = { 0 };
    p.sx = (s8)((s32)(h & 0xFF) - 128);
    p.sy = (s8)((s32)((h >> 8) & 0xFF) - 128);
    if (((h >> 16) & 3) == 0) p.sx = p.sy = 0;
    u32 b = (h >> 18) & 15;
    bool first = t == start;
    if (b < 4 && first) p.buttons = SM_PAD_A;
    else if (b == 4 && first) p.buttons = SM_PAD_B;
    else if (b == 5 && first) p.buttons = SM_PAD_X;
    else if (b == 6) { p.buttons = SM_PAD_R; p.r = 255; }
    else if (b == 7 && first) p.buttons = SM_PAD_Z;
    else if (b == 8 && first) p.cx = (s8)((h >> 24) & 1 ? 127 : -127);
    else if (b == 9 && first) p.cy = (s8)((h >> 25) & 1 ? 127 : -127);
    return p;
}

// The stage's rightmost grabbable ledge in e's view (its units): a floor's right end with SM_SURF_LEDGE_R.
static bool right_ledge(const World *w, const Entity *e, Vec2 *out)
{
    if (!world_stage_for(w, e->game)) return false;
    Stage st = world_stage_view_for(w, e->game);
    bool any = false;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        if (!(stage_line_surf(&st, l, stage_line_nsegs(&st, l) - 1)->flags & SM_SURF_LEDGE_R) &&
            !(stage_line_surf(&st, l, 0)->flags & SM_SURF_LEDGE_R))
            continue;
        Vec2 p = stage_line_end(&st, l, true);
        if (!any || p.x > out->x) *out = p, any = true;
    }
    return any;
}

// A fighter going for the right ledge, from the state alone (so rollback resims give the same pads): run
// to it, turn round short of it, jump backward past it, drift back into it facing the stage; on the
// ledge, climb up every 90 ticks.
static SmPad ledge_pad(const World *w, const Entity *e, long t)
{
    SmPad p = { 0 };
    Vec2 L;
    if (!e || !right_ledge(w, e, &L)) return p;
    f32 u = 1.0F / scale_of(w, e);   // canonical units -> the fighter's
    f32 x = e->posture.pos.x, y = e->posture.pos.y;
    const GameModule *g = entity_game(w, e);
    s32 f = 0;
    if (g->xg && g->xg->ledge_held && g->xg->ledge_held(w, e, &f) >= 0) {
        if (t % 90 == 0) p.sy = 127;   // get up
        return p;
    }
    if (e->situation == SM_GROUND) {
        if (e->posture.facing > 0 && x < L.x - 12.0F * u) p.sx = 100;
        else if (e->posture.facing > 0) p.sx = -60;                          // turn round
        else if (x > L.x - 16.0F * u) p.buttons = (t & 1) ? SM_PAD_X : 0;    // jump up
        else p.sx = 100;                                                     // step back toward it
    } else {
        // rising: drift out past it; then back into it, facing the stage
        if (y > L.y + 8.0F * u && x < L.x + 5.0F * u) p.sx = 100;
        else if (x > L.x + 2.0F * u) p.sx = -100;
    }
    return p;
}

// The stage's outermost grabbable ledge on one side (side +1 right, -1 left) in e's view (its units).
static bool side_ledge(const World *w, const Entity *e, s32 side, Vec2 *out)
{
    if (!world_stage_for(w, e->game)) return false;
    Stage st = world_stage_view_for(w, e->game);
    u32 need = side > 0 ? SM_SURF_LEDGE_R : SM_SURF_LEDGE_L;
    bool any = false;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        s32 seg = side > 0 ? stage_line_nsegs(&st, l) - 1 : 0;
        if (!(stage_line_surf(&st, l, seg)->flags & need)) continue;
        Vec2 p = stage_line_end(&st, l, side > 0);
        if (!any || (f32)side * (p.x - out->x) > 0.0F) *out = p, any = true;
    }
    return any;
}

static bool holds_ledge(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    s32 f = 0;
    return g->xg && g->xg->ledge_held && g->xg->ledge_held(w, e, &f) >= 0;
}

// --inputs ledgefight (XG-LEDGE): slot 0 goes for one ledge (the side changes every 700 ticks), catches it and leaves it
// each way in turn after a varying wait (climb, attack, roll, jump, drop, away); slot 1 stands near the same ledge
// and hits whoever is on or at it (down smash, down tilt, forward smash toward the ledge, jab, a grab, a hop off with
// an aerial), and every third period goes for the ledge itself (a catch against a holder: the trump / occupancy); slots 2
// and 3 go for the ledges as slot 0 does, out of step with it.
// Back to the stage from beside or below the ledge L on `side`: out from under the stage first, then up and in, a jump and
// the up special when low. In e's units.
static SmPad recover_pad(const Entity *e, s32 side, Vec2 L, f32 u, long t)
{
    SmPad p = { 0 };
    f32 x = e->posture.pos.x, y = e->posture.pos.y, s = (f32)side;
    f32 out = s * (x - L.x);   // how far out past the ledge
    if (y < L.y - 4.0F * u && out < 6.0F * u) p.sx = (s8)(side * 100);   // under the stage: out
    else if (y > L.y - 4.0F * u && out < 0.5F * u) p.sx = (s8)(side * 45);   // above it: just past it, then down by it facing the stage
    else if (out > 3.0F * u) p.sx = (s8)(-side * (out > 8.0F * u ? 100 : 60));
    if (y < L.y - 20.0F * u && (t % 20) == 0) p.buttons = SM_PAD_X;
    if (y < L.y - 45.0F * u && (t % 30) == 15) { p.sx = (s8)(out < 6.0F * u ? side * 60 : -side * 60); p.sy = 110; p.buttons = SM_PAD_B; }
    return p;
}

// Off the stage (beside a ledge, or below the main floor): the side of the nearer ledge, else 0.
static s32 offstage(const World *w, const Entity *e, Vec2 *at)
{
    Vec2 l, r;
    if (e->situation == SM_GROUND || !side_ledge(w, e, -1, &l) || !side_ledge(w, e, 1, &r)) return 0;
    f32 x = e->posture.pos.x, y = e->posture.pos.y;
    s32 near = x - l.x < r.x - x ? -1 : 1;
    if (x < l.x || x > r.x || y < (near < 0 ? l.y : r.y)) {
        *at = near < 0 ? l : r;
        return near;
    }
    return 0;
}

// Grounded on a platform above the main floor's ledges: through it (a flick down).
static bool on_platform(const Entity *e, Vec2 L, f32 u) { return e->situation == SM_GROUND && e->posture.pos.y > L.y + 5.0F * u; }

static SmPad ledge_go(const World *w, const Entity *e, s32 side, long t)
{
    SmPad p = { 0 };
    Vec2 L;
    if (!side_ledge(w, e, side, &L)) return p;
    f32 u = 1.0F / scale_of(w, e);
    f32 x = e->posture.pos.x;
    Vec2 O;
    s32 os = offstage(w, e, &O);
    if (os) return recover_pad(e, os, O, u, t);
    if (on_platform(e, L, u)) {
        p.sy = (t % 6) == 0 ? 0 : -127;
        return p;
    }
    if (e->situation == SM_GROUND) {
        f32 in = (f32)side * (L.x - x);   // how far inside the ledge
        if (e->posture.facing == side && in > 12.0F * u) p.sx = (s8)(side * (in > 30.0F * u ? 100 : 55));
        else if (e->posture.facing == side) p.sx = (s8)(-side * 60);       // turn round
        else if (in < 16.0F * u) p.buttons = (t & 1) ? SM_PAD_X : 0;        // jump up
        else p.sx = (s8)(side * 100);                                        // step back toward it
        return p;
    }
    return recover_pad(e, side, L, u, t);
}

static SmPad ledgefight_pad(const World *w, const Entity *me, long t, s32 slot, u32 seed)
{
    SmPad p = { 0 };
    if (!me) return p;
    long tt = t + (slot >= 2 ? 350 * (slot - 1) : 0);   // (more than two: the third and fourth go for the ledges too, half a period behind)
    s32 side = ((tt / 700) & 1) ? -1 : 1;
    bool both = (tt / 700) % 3 == 2 || slot >= 2;
    if (holds_ledge(w, me)) {
        // a wait of 0 .. 60 ticks, then one of the six ways off
        u32 h = hash3(seed, (u32)slot, (u32)(t / 64));
        long c = t % 64;
        if (c < (long)(h % 40u)) return p;
        switch ((h >> 8) % 6u) {
        case 0: p.sy = 127; break;                                   // climb
        case 1: if (c & 1) p.buttons = SM_PAD_A; break;              // attack
        case 2: p.buttons = me->game == SM_GAME_SSB64 ? (SM_PAD_Z | SM_PAD_R) : SM_PAD_R; p.r = 255; break;   // roll (SSB64's: Z)
        case 3: if (c & 1) p.buttons = SM_PAD_X; break;              // jump
        case 4: p.sy = -127; break;                                  // drop
        default: p.sx = (s8)(me->posture.facing * -127); break;      // away
        }
        return p;
    }
    if (slot == 0 || both) return ledge_go(w, me, side, t + slot);
    // the guard: on the stage, a few units in from the ledge, facing it
    Vec2 L;
    if (!side_ledge(w, me, side, &L)) return p;
    f32 u = 1.0F / scale_of(w, me), x = me->posture.pos.x, s = (f32)side;
    u32 h = hash3(seed, 7u, (u32)(t / 25));
    f32 want = (6.0F + (f32)(h % 20u)) * u;
    f32 in = s * (L.x - x);
    Vec2 O;
    s32 os = offstage(w, me, &O);
    if (os) return recover_pad(me, os, O, u, t);
    if (on_platform(me, L, u)) {
        p.sy = (t % 6) == 0 ? 0 : -127;
        return p;
    }
    if (me->situation != SM_GROUND) {
        if (((h >> 12) & 3) == 0 && (t % 25) == 4) p.buttons = SM_PAD_A;    // an aerial
        return p;
    }
    if (in > want + 6.0F * u) { p.sx = (s8)(side * (in > want + 30.0F * u ? 100 : 45)); return p; }
    if (in < want - 6.0F * u) { p.sx = (s8)(-side * 45); return p; }
    if (me->posture.facing != side) { p.sx = (s8)(side * 50); return p; }
    long c = t % 25;
    if (c != 2) return p;
    switch ((h >> 8) % 7u) {
    case 0: p.cy = -127; break;                                      // down smash
    case 1: p.sy = -100; p.buttons = SM_PAD_A; break;                // down tilt
    case 2: p.cx = (s8)(side * 127); break;                          // forward smash
    case 3: p.buttons = SM_PAD_A; break;                             // jab
    case 4: p.buttons = SM_PAD_Z; break;                             // grab
    case 5: p.sx = (s8)(side * 100); p.buttons = SM_PAD_X; break;    // hop off (the aerial above)
    default: p.sy = -100; p.buttons = SM_PAD_B; break;               // down special
    }
    return p;
}

// Grabs (M7c), from the state alone: walk to the other fighter and grab (Z, then Z+A: SSB64's is A with Z
// held); holding, pummel with A for a while, then throw in a direction that changes every hold; held, mash;
// now and then a jab, for grab-versus-hit on one frame.
static SmPad grab_pad(const World *w, const Entity *me, const Entity *other, long t, s32 slot, bool trade)
{
    SmPad p = { 0 };
    if (!me || !other) return p;
    s32 mi = entity_index(w, me);
    if (xg_held_by(w, me) >= 0) {   // held across games: mash (a human's pace: a press every 8 ticks)
        if (t % 8 == 0) p.buttons = (t / 8) & 1 ? SM_PAD_A : SM_PAD_B;
        p.sx = (s8)((t / 16) & 1 ? 100 : -100);
        return p;
    }
    f32 dx = other->posture.pos.x * scale_of(w, other) - me->posture.pos.x * scale_of(w, me);
    s32 dir = dx < 0.0F ? -1 : 1;
    long c = (t + slot * 11) % 150;
    if (trade && slot == (s32)((t / 600) & 1) && xg_holding(w, me) < 0) {
        // the attacker of --inputs trade: close in and jab or tilt every few ticks
        if (sm_absf(dx) > 8.0F) p.sx = (s8)(dir * 100);
        else if (me->posture.facing != dir) p.sx = (s8)(dir * 60);
        else if (t % 5 == 0) p.buttons = SM_PAD_A;
        else if (t % 17 == 3) { p.sx = (s8)(dir * 70); p.buttons = SM_PAD_A; }
        return p;
    }
    if (xg_holding(w, me) >= 0 || (me->game == other->game && sm_absf(dx) < 14.0F && c > 20 && c < 100)) {
        // holding (or, between two of one game, near: the same pattern): pummel, then throw
        if (c < 40 || (c >= 75 && c < 115)) {
            if (c % 13 == 0) p.buttons = SM_PAD_A;
        } else {
            u32 k = (u32)(t / 150 + (u32)mi) % 4u;
            if (k == 0) p.sx = (s8)(dir * 127);
            else if (k == 1) p.sx = (s8)(-dir * 127);
            else if (k == 2) p.sy = 127;
            else p.sy = -127;
        }
        return p;
    }
    (void)mi;
    // on another floor (a platform): the upper one drops through, the lower one jumps now and then
    f32 dy = other->posture.pos.y * scale_of(w, other) - me->posture.pos.y * scale_of(w, me);
    if (dy < -10.0F && me->situation == SM_GROUND) {
        if ((t % 12) < 2) p.sy = -127;   // (a tap: a held stick only crouches in some games)
        return p;
    }
    if (dy > 10.0F && me->situation == SM_GROUND && (t % 40) < 2) p.buttons = SM_PAD_X;
    if (sm_absf(dx) > 6.0F) {
        p.sx = (s8)(dir * 100);
        if (c == 7) p.buttons = SM_PAD_A;   // a jab on the way in
        return p;
    }
    if (sm_absf(dx) < 1.5F) {   // on top of each other: step back (turning round each tick would be all it does)
        p.sx = (s8)(-me->posture.facing * 70);
        return p;
    }
    if (me->posture.facing != dir) {   // it went past: turn round first
        p.sx = (s8)(dir * 60);
        return p;
    }
    // (a grab every 37 ticks: out of step with a 30-frame whiff, so the fighter is seen out of its catch)
    if (c % 37 == 0) p.buttons = SM_PAD_Z;
    else if (c % 37 == 1) p.buttons = SM_PAD_Z | SM_PAD_A;
    else if (c == 77) p.buttons = SM_PAD_A;   // a jab now and then (grab against hit)
    return p;
}

// Projectiles (M7c): slot 0 shoots its neutral special every 40 ticks from 30-60 units away; slot 1 reflects
// (down special) every 50 ticks and shields now and then; they swap every 900 ticks.
static SmPad proj_pad(const World *w, const Entity *me, const Entity *other, long t, s32 slot)
{
    SmPad p = { 0 };
    if (!me || !other) return p;
    f32 dx = other->posture.pos.x * scale_of(w, other) - me->posture.pos.x * scale_of(w, me);
    s32 dir = dx < 0.0F ? -1 : 1;
    bool shooter = ((t / 900) & 1) ? slot == 1 : slot == 0;
    if (shooter) {
        f32 d = sm_absf(dx);
        if (d < 30.0F) p.sx = (s8)(-dir * 100);
        else if (d > 60.0F) p.sx = (s8)(dir * 100);
        else if (me->posture.facing != dir) p.sx = (s8)(dir * 60);
        else if (t % 40 < 2) p.buttons = SM_PAD_B;
        return p;
    }
    long c = t % 50;
    if (c < 2 && ((t / 50) % 3) == 2) {
        p.buttons = SM_PAD_B;   // every third time it shoots back (projectile against projectile)
    } else if (c < 2) {
        p.sy = -127;
        p.buttons = SM_PAD_B;
    } else if (c < 26 && ((t / 50) % 3) != 2) {
        p.buttons = SM_PAD_B;   // held: the reflector stays up (Brawl's and Melee's loop while B is held)
    } else if (c > 30 && c < 38 && ((t / 50) & 1)) {
        p.r = 255;
        p.buttons = SM_PAD_R;
    } else if (me->posture.facing != -dir && c > 40) {
        p.sx = (s8)(-dir * 40);   // face the shooter
    }
    return p;
}

// --inputs ride, from the state alone: get onto the stage's moving floors and ride them. A floor line moves when its
// object does this frame (StageObject.vel or a linear part: state, so rollback resims give the same pads). Grounded
// on a moving floor: stand, a jump every 300 ticks (each port at its own phase). Elsewhere, the nearest moving floor
// within reach (60 across, 40 up, 10 down, canonical units) is the target: walk under it and jump up onto it, steer
// onto it in the air. In the air with no floor under it: steer toward the nearest floor that's there and, while below
// it, jump (each game's jumps; every fourth try the up special). The ride checks (ride_check) judge the result.
static bool line_moving(const Stage *st, s32 l)
{
    const StageObject *o = &st->objects[st->lines[l].object];
    return o->vel.x != 0.0F || o->vel.y != 0.0F || stage_obj_linear(o);
}

static SmPad ride_pad(World *w, const Entity *e, long t, s32 slot)
{
    SmPad p = { 0 };
    if (!e) return p;
    GameId was = sim_view_ent(w, e);
    Stage st = world_stage_view(w);
    Vec2 me = { e->posture.pos.x, e->posture.pos.y };
    f32 below = 0.0F, u = 1.0F / scale_of(w, e);
    s32 under = env_floor_below(w, me, &below);
    sim_view_as(w, was);
    s32 fl = e->coll.floor_line;
    bool ground = e->situation == SM_GROUND;
    if (ground && fl >= 0 && fl < st.nlines && line_moving(&st, fl)) {
        if ((t + slot * 75) % 300 == 0) p.buttons = SM_PAD_X;
        return p;
    }
    // the target: the nearest moving floor within reach
    bool tgt = false;
    Vec2 ta = { 0, 0 }, tb = { 0, 0 };
    f32 td = 0.0F;
    for (s32 l = 0; l < stage_nlines_own(&st); l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l) || !line_moving(&st, l)) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
        if (a.x > b.x) { Vec2 c = a; a = b; b = c; }
        if (b.x - a.x < 6.0F * u) continue;   // (a sliver)
        f32 cx = me.x < a.x ? a.x : me.x > b.x ? b.x : me.x, cy = (a.y + b.y) * 0.5F;
        f32 dx = sm_absf(cx - me.x), dy = cy - me.y;
        if (dx > 60.0F * u || dy > 40.0F * u || dy < -10.0F * u) continue;
        f32 d = dx + sm_absf(dy);
        if (!tgt || d < td) tgt = true, td = d, ta = a, tb = b;
    }
    if (tgt) {
        f32 in = 3.0F * u, cx = (ta.x + tb.x) * 0.5F;
        bool over = me.x > ta.x + in && me.x < tb.x - in;
        if (!over) p.sx = (s8)(cx < me.x ? -100 : 100);
        if (ground && (ta.y + tb.y) * 0.5F > me.y + 2.0F * u && me.x > ta.x - 15.0F * u && me.x < tb.x + 15.0F * u && (t % 30) < 2)
            p.buttons = SM_PAD_X;
        if (!ground && (ta.y + tb.y) * 0.5F > me.y && (t % 20) == 0) p.buttons = SM_PAD_X;
        return p;
    }
    if (ground) {
        if ((t + slot * 75) % 300 == 0) p.buttons = SM_PAD_X;
        return p;
    }
    if (under >= 0) return p;
    bool any = false;
    Vec2 best = { 0.0F, 0.0F };
    f32 bd = 0.0F;
    for (s32 l = 0; l < stage_nlines_own(&st); l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l), m = { (a.x + b.x) * 0.5F, (a.y + b.y) * 0.5F };
        f32 d = sm_absf(m.x - me.x) + sm_absf(m.y - me.y);
        if (!any || d < bd) any = true, bd = d, best = m;
    }
    if (!any) return p;
    p.sx = (s8)(best.x < me.x ? -100 : 100);
    if (me.y < best.y && (t % 20) == 0) {
        if ((t / 20) % 4 == 3) p.buttons = SM_PAD_B, p.sy = 100, p.sx = 0;
        else p.buttons = SM_PAD_X;
    }
    return p;
}

static SmPad s_pads[MAXP];

static void compute_pads(Run *r, long t)
{
    World *w = &r->sim->world;
    memset(s_pads, 0, sizeof s_pads);
    for (s32 slot = 0; slot < r->o->np; slot++) {
        s32 port = r->port_of[slot];
        // the other fighter's side
        const Entity *me = NULL, *other = NULL;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER) continue;
            if (e->fighter.port == port) me = e;
            else if (!other) other = e;
        }
        s32 dir = (me && other && other->posture.pos.x * scale_of(w, other) < me->posture.pos.x * scale_of(w, me)) ? -1 : 1;   // (canonical units)
        SmPad p = r->o->ride ? ride_pad(w, me, t, slot) : r->o->ledgefight ? ledgefight_pad(w, me, t, slot, r->seed) : r->o->ledge ? ledge_pad(w, me, t) : r->o->grab ? grab_pad(w, me, other, t, slot, r->o->trade) : r->o->proj ? proj_pad(w, me, other, t, slot)
                  : r->o->random ? random_pad(r->seed, t, slot) : script_pad(t, slot, dir);
        if (r->mirror && r->o->random) {   // the script reads the other side itself
            p.sx = (s8)(p.sx == -128 ? 127 : -p.sx);
            p.cx = (s8)(p.cx == -128 ? 127 : -p.cx);
        }
        if (port >= 0 && port < MAXP) s_pads[port] = p;
    }
}

// --- checks ----------------------------------------------------------------------------------------------

static bool finite3(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

static void put_canaries(World *w, Run *r)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        r->serial[i] = e->link.serial;
        u32 n = ext_size(e->game);
        memset(e->game_ext + n, CANARY, sizeof e->game_ext - n);
    }
}

static void check(Run *r, long t)
{
    World *w = &r->sim->world;
    if (w->hitlog.overflow) {
        r->overflows++;
        fail(r, "hit log overflow (%g)", t, -1, 0);
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        if (!finite3(e->posture.pos)) fail(r, "position not finite (%g)", t, i, 0);
        for (u32 k = 0; k < KIN_COUNT; k++)
            if (!finite3(e->kin.ch[k])) fail(r, "velocity channel not finite (%g)", t, i, k);
        if (!isfinite(e->fighter.percent) || e->fighter.percent < 0.0F || e->fighter.percent > 1100.0F)
            fail(r, "percent %g", t, i, e->fighter.percent);
        if (e->fighter.hitlag > 60) fail(r, "hitlag %g", t, i, e->fighter.hitlag);
        u32 n = ext_size(e->game);
        if (e->link.serial != r->serial[i]) {   // a new entity in the slot (a revival's world_reset_entity): new canaries
            r->serial[i] = e->link.serial;
            memset(e->game_ext + n, CANARY, sizeof e->game_ext - n);
        }
        for (u32 b = n; b < sizeof e->game_ext; b++)
            if (e->game_ext[b] != CANARY) {
                fail(r, "game_ext written past its game's block at byte %g", t, i, b);
                memset(e->game_ext + n, CANARY, sizeof e->game_ext - n);
                break;
            }
        // stuck: one state for 20 s (the idle states aside: Melee's Wait 14 and squat 40, Brawl's Wait 0); the core's
        // hitstun field isn't a live counter in every game, so it isn't read
        bool idle = idle_state(e) || e->fighter.role == SM_BODY_COMPANION;   // (Luma's frame isn't its status's)
        if (e->sm.id == r->last_state[i] && !idle) {
            if (++r->same_state[i] > 1200) fail(r, "stuck in state %g", t, i, e->sm.id);
        } else {
            r->same_state[i] = 0;
        }
        r->last_state[i] = e->sm.id;
        s32 port = e->fighter.port;
        if (port >= 0 && port < MAXP) {
            const GameModule *g = entity_game(w, e);
            s32 f = 0;
            bool held = g->xg && g->xg->ledge_held && g->xg->ledge_held(w, e, &f) >= 0;
            bool ground = e->situation == SM_GROUND;
            f32 y = e->posture.pos.y * scale_of(w, e);   // canonical units
            // a platform: above the main floor, below the revival platforms
            if (ground && y > 5.0F && y < 80.0F) r->plat[port]++;
            if (held) r->ledge[port]++;
            if (r->seen[i]) {
                if (held && !r->was_ledge[i]) r->catches[port]++;
                // a jump: it left the ground and rose within two ticks; a drop: it left a platform falling
                if (!isnan(r->takeoff[i])) {
                    if (y > r->takeoff[i] + 0.1F) r->jumps[port]++, r->takeoff[i] = NAN;
                    else if (ground || y < r->takeoff[i] - 0.5F) {
                        if (r->takeoff[i] > 5.0F && r->takeoff[i] < 80.0F && !ground) r->drops[port]++;
                        r->takeoff[i] = NAN;
                    }
                }
                if (r->was_ground[i] && !ground && !held) r->takeoff[i] = r->was_y[i];
                if (!r->was_ground[i] && ground) r->lands[port]++;
            } else {
                r->takeoff[i] = NAN;
            }
            // falling by a ledge, facing it, in the air and not holding one: a tick the fighter could have caught it (near[side]); a side
            // with many such ticks and no catch is a ledge the fighter can't take (XG-LEDGE)
            for (s32 sd = -1; sd <= 1 && r->seen[i] && !held && e->situation == SM_AIR && y < r->was_y[i]; sd += 2) {
                Vec2 L;
                if (e->posture.facing != -sd || e->fighter.role != SM_BODY_LEADER || !side_ledge(w, e, sd, &L)) continue;
                f32 k = scale_of(w, e), dx = (f32)sd * (e->posture.pos.x - L.x) * k, dy = (e->posture.pos.y - L.y) * k;
                if (dx > -2.0F && dx < 6.0F && dy > -14.0F && dy < 2.0F) {
                    const s32 k = sd > 0;
                    r->near[port][k]++;
                    if (r->catch_side[port][k] && t - r->left_t[port] > REGRAB_LOCK && ++r->near_since[port][k] == REGRAB_MIN && !r->regrab_bad[port][k]) {
                        // a ledge the fighter caught before and now doesn't: something of the last catch or of the way it left is kept
                        r->regrab_bad[port][k] = 1;
                        fail(r, "a ledge caught before not caught again (%g ticks by it since)", t, i, (double)REGRAB_MIN);
                        if (r->fails <= 20)
                            fprintf(stderr, "  the %s ledge, caught %ld times; it left the last one at tick %ld into state %d (%s)\n", k ? "right" : "left",
                                    r->catch_side[port][k], r->left_t[port], r->left_state[port], r->left_air[port] ? "air" : "ground");
                    }
                }
            }
            r->seen[i] = 1;
            r->was_ground[i] = ground;
            r->was_ledge[i] = held;
            r->was_y[i] = y;
        }
    }
    // hitlag pairing (crossgame.md §2.6): a cross-game hit's victim and attacker freeze alike
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *ev = &w->hitlog.ev[k];
        if (ev->kind != SM_HEV_DAMAGE || ev->attacker < 0 || ev->victim < 0) continue;
        const Entity *a = &w->entities[ev->attacker], *v = &w->entities[ev->victim];
        if (a->kind != SM_KIND_FIGHTER || a->game == v->game) continue;
        s32 la = hitlag_left(w, a), lv = hitlag_left(w, v);
        if (la == lv) r->lag_same++;
        else {
            r->lag_diff++;
            if (getenv("XG_VERBOSE")) fprintf(stderr, "lag differ t%ld: atk %d (game %u, state %d, hitlag %d) vic %d (game %u, state %d, hitlag %d, ev hitlag %d)\n", t, ev->attacker, a->game, a->sm.id, la, ev->victim, v->game, v->sm.id, lv, ev->hitlag);
        }
    }
    // ledges are exclusive across games (xg_ledge_taken): never two games' fighters on one ledge
    s32 hl[SM_MAX_ENTITIES], hf[SM_MAX_ENTITIES];
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        const GameModule *g = e->kind == SM_KIND_FIGHTER ? entity_game(w, e) : NULL;
        hl[i] = g && g->xg && g->xg->ledge_held ? g->xg->ledge_held(w, e, &hf[i]) : -1;
        // a hold reported far from the ledge it names, for long: an occupancy never let go, which keeps every other game's
        // fighter off that ledge for good (XG-LEDGE: an SSB64 fighter on Brawl's Battlefield that could no longer catch one ledge)
        if (hl[i] >= 0 && e->kind == SM_KIND_FIGHTER) {
            Stage st = world_stage_view_for(w, e->game);
            f32 d = 0.0F;
            if (hl[i] < st.nlines) {
                Vec2 end = stage_line_end(&st, hl[i], hf[i] < 0);
                f32 dx = (e->posture.pos.x - end.x) * scale_of(w, e), dy = (e->posture.pos.y - end.y) * scale_of(w, e);
                d = sqrtf(dx * dx + dy * dy);
            }
            if (hl[i] >= st.nlines || d > 80.0F) {   // (a tether's hang holds the ledge from up to some 60 away: Brawl's vine)
                if (++r->afar[i] == 40) {
                    r->stale++;
                    fail(r, "holds a ledge from afar (state %g)", t, i, e->sm.id);
                    if (getenv("XG_VERBOSE")) fprintf(stderr, "  game %u line %d facing %d at (%g, %g), %g away\n", e->game, hl[i], hf[i], (double)e->posture.pos.x, (double)e->posture.pos.y, (double)d);
                }
            } else {
                r->afar[i] = 0;
            }
            s32 port = e->fighter.port;
            if (port >= 0 && port < MAXP && r->prev_hl[i] < 0) {
                r->catch_side[port][hf[i] < 0 ? 1 : 0]++;
                r->near_since[port][hf[i] < 0 ? 1 : 0] = 0;
            }
        } else {
            r->afar[i] = 0;
            // left a ledge: when, and into what (the regrab check's report)
            s32 port = e->kind == SM_KIND_FIGHTER ? e->fighter.port : -1;
            if (port >= 0 && port < MAXP && r->prev_hl[i] >= 0 && t > 0) {
                r->left_t[port] = t;
                r->left_state[port] = e->sm.id;
                r->left_air[port] = e->situation != SM_GROUND;
            }
        }
        if (hl[i] >= 0) hl[i] = xg_line_key(w, e->game, hl[i]);   // the stage's own line (views differ)
        for (s32 j = 0; j < i && hl[i] >= 0; j++)
            if (hl[j] == hl[i] && hf[j] == hf[i] && w->entities[j].game != e->game) {
                fail(r, "two games' fighters on ledge %g", t, i, hl[i]);
                if (getenv("XG_VERBOSE"))
                    fprintf(stderr, "  with entity %d: game %u state %d / game %u state %d\n", j, w->entities[j].game, w->entities[j].sm.id, e->game, e->sm.id);
            }
    }
    // trumps across games: one lets go of a ledge on the tick another game's fighter takes it
    for (s32 i = 0; i < w->nentities && t > 0; i++) {
        if (r->prev_hl[i] < 0 || hl[i] == r->prev_hl[i]) continue;
        for (s32 j = 0; j < w->nentities; j++)
            if (j != i && hl[j] == r->prev_hl[i] && hf[j] == r->prev_hf[i] && r->prev_hl[j] != hl[j] &&
                w->entities[j].game != w->entities[i].game)
                r->trumps++;
    }
    for (s32 i = 0; i < w->nentities; i++) {
        r->prev_hl[i] = hl[i];
        r->prev_hf[i] = hf[i];
    }
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *ev = &w->hitlog.ev[k];
        if (ev->kind == SM_HEV_HIT) {
            r->hits++;
            if (ev->xg >= 0 && ev->attacker >= 0 && ev->victim >= 0 && w->entities[ev->attacker].game != w->entities[ev->victim].game)
                r->xhits++;
        }
        // grabs and articles across games (M7c); an article's slot may be gone by now: its XHit says whose
        const XHit *x = xg_get(w, ev->xg);
        bool cross = ev->attacker >= 0 && ev->victim >= 0 && x && x->game != w->entities[ev->victim].game;
        if (ev->kind == SM_HEV_GRAB && ev->attacker >= 0 && ev->victim >= 0 && w->entities[ev->attacker].game != w->entities[ev->victim].game)
            r->grabs++;
        if (cross && (x->flags & XHF_ARTICLE)) {
            if (ev->kind == SM_HEV_HIT) r->proj_hits++;
            else if (ev->kind == SM_HEV_SHIELD) r->proj_shields++;
            else if (ev->kind == SM_HEV_REFLECT || ev->kind == SM_HEV_ABSORB) r->proj_reflects++;
        }
        if (ev->kind == SM_HEV_CLANK && ev->attacker >= 0 && ev->victim >= 0 && ev->attacker < w->nentities && ev->victim < w->nentities) {
            const Entity *a = &w->entities[ev->attacker], *b = &w->entities[ev->victim];
            if (a->kind == SM_KIND_ARTICLE && b->kind == SM_KIND_ARTICLE && a->game != b->game) r->proj_clanks++;
        }
    }
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *g = &w->hitlog.ev[k];
        if (g->kind != SM_HEV_GRAB || g->attacker < 0 || g->victim < 0 || w->entities[g->attacker].game == w->entities[g->victim].game) continue;
        for (u32 j = 0; j < w->hitlog.n; j++)
            if (w->hitlog.ev[j].kind == SM_HEV_HIT && w->hitlog.ev[j].attacker == g->victim && w->hitlog.ev[j].victim == g->attacker) {
                r->trade_ticks++;
                if (r->o->grab_rule == SM_XG_GRAB_WINS || r->o->grab_rule == SM_XG_GRAB_HIT_WINS)
                    fail(r, "a grab and its victim's hit on the grabber on one frame (rule %g)", t, g->attacker, r->o->grab_rule);
                break;
            }
    }
    for (u32 k = 0; k < w->xhits.n; k++) {
        const XHit *x = &w->xhits.h[k];
        if (x->flags & XHF_THROW) r->throws++;
        else if (x->contact == SM_XC_HIT && x->target >= 0 && !(x->flags & (XHF_ARTICLE | XHF_DEFERRED))) {
            // a pummel: a hit on the fighter its attacker held, which the victim's game never logged
            bool logged = false;
            for (u32 j = 0; j < w->hitlog.n && !logged; j++) logged = w->hitlog.ev[j].xg == (s8)k;
            if (!logged) r->pummels++;
        }
    }
    // the holds across games: both sides fighters in play, the held one pinned by its holder, not for ever
    long held_now[SM_MAX_ENTITIES] = { 0 };
    for (u32 k = 0; k < w->xholds.n; k++) {
        const XHold *hd = &w->xholds.h[k];
        if (hd->held < 0 || hd->held >= w->nentities || hd->holder < 0 || hd->holder >= w->nentities) {
            fail(r, "a hold names no entity (%g)", t, hd->held, 0);
            continue;
        }
        const Entity *v = &w->entities[hd->held], *g = &w->entities[hd->holder];
        if (v->kind != SM_KIND_FIGHTER || g->kind != SM_KIND_FIGHTER) fail(r, "a hold of a non-fighter (%g)", t, hd->held, 0);
        if (v->game == g->game) fail(r, "a hold of one game's pair (%g)", t, hd->held, 0);
        f32 dx = v->posture.pos.x * scale_of(w, v) - g->posture.pos.x * scale_of(w, g);
        f32 dy = v->posture.pos.y * scale_of(w, v) - g->posture.pos.y * scale_of(w, g);
        // (a tether's pull, SSB64 Samus's grapple, takes a few ticks to bring it in; a hidden one may ride the star an Inhale spat, far off)
        if ((sm_absf(dx) > 40.0F || sm_absf(dy) > 40.0F) && w->tick - hd->since > 15 && !hd->hide)
            fail(r, "held fighter %g units from its holder", t, hd->held, sm_absf(dx) + sm_absf(dy));
        held_now[hd->held] = r->cur_hold[hd->held] + 1;
    }
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        r->cur_hold[i] = held_now[i];
        if (held_now[i] > r->hold_max) r->hold_max = held_now[i];
        if (held_now[i] > 1500) fail(r, "held for %g ticks", t, i, (double)held_now[i]);
    }
}

// --- the ride checks ---------------------------------------------------------------------------------------------
// A grounded fighter of any game on any game's stage, moving floors included: its floor line is there, it stands on
// that line's surface, and while it stands idle (20 ticks in a standing state on the same line) it moves as the point
// of the floor under it does (the line's object last tick and now, in its game's units). Report only.

static StageObject s_prev_obj[SM_STAGE_OBJ_CAP];
static Vec3 s_prev_pos[SM_MAX_ENTITIES];

static Vec2 obj_inverse(const StageObject *o, Vec2 p)
{
    f32 a = 1.0F + o->lin[0], b = o->lin[1], c = o->lin[2], d = 1.0F + o->lin[3];
    f32 det = a * d - b * c;
    f32 x = p.x - o->offset.x, y = p.y - o->offset.y;
    if (sm_absf(det) < 1e-12F) return (Vec2){ x, y };
    return (Vec2){ (d * x - b * y) / det, (a * y - c * x) / det };
}

// A moving floor that went through an airborne fighter: last tick the fighter stood on or above the line (where the
// line was), now it's below where the line is, inside its ends both times (drop-through platforms aside).
static f32 line_y_at(const StageObject *o, Vec2 a, Vec2 b, f32 x, bool *in)
{
    Vec2 p = stage_obj_point(o, a), q = stage_obj_point(o, b);
    if (p.x > q.x) { Vec2 c = p; p = q; q = c; }
    *in = x > p.x && x < q.x && q.x - p.x > 0.001F;
    return *in ? p.y + (q.y - p.y) * ((x - p.x) / (q.x - p.x)) : 0.0F;
}

static void tunnel_check(Run *r, long t, s32 i, const Entity *e)
{
    World *w = &r->sim->world;
    s32 port = e->fighter.port;
    GameId was = sim_view_ent(w, e);
    Stage st = world_stage_view(w);
    const StageView *sv = world_view_for(w, e->game);
    f32 k = sv ? sv->k : 1.0F, u = 1.0F / scale_of(w, e);
    // (the body's feet: its collision shape's bottom, which isn't its origin in every game)
    f32 fb = e->coll.diamond.bottom;
    Vec2 p0 = { s_prev_pos[i].x, s_prev_pos[i].y + fb }, p1 = { e->posture.pos.x, e->posture.pos.y + fb };
    for (s32 l = 0; l < st.nlines; l++) {
        const StageLine *ln = &st.lines[l];
        if (ln->kind != SM_LINE_FLOOR || !stage_line_on(&st, l) || ln->object < 0 || ln->object >= SM_STAGE_OBJ_CAP) continue;
        if (stage_line_flags(&st, l, 0) & SM_SURF_PASS) continue;
        StageObject po = s_prev_obj[ln->object];
        const StageObject *no = &st.objects[ln->object];
        if (po.flags & SM_OBJ_OFF) continue;
        po.offset = (Vec2){ po.offset.x * k, po.offset.y * k };
        if (po.offset.x == no->offset.x && po.offset.y == no->offset.y && !memcmp(po.lin, no->lin, sizeof po.lin)) continue;
        Vec2 a = st.verts[ln->v0].pos, b = st.verts[ln->v0 + ln->nverts - 1].pos;
        bool in0, in1;
        f32 y0 = line_y_at(&po, a, b, p0.x, &in0), y1 = line_y_at(no, a, b, p1.x, &in1);
        if (!in0 || !in1 || p0.y < y0 - 0.05F * u || p1.y > y1 - 0.5F * u) continue;
        r->tunnels[port]++;
        if (getenv("XG_VERBOSE") && r->tunnels[port] <= 3)
            fprintf(stderr, "ride: t%ld %s went through moving floor %d (%g above it, then %g below)\n", t, r->o->name[port], l,
                    (double)((p0.y - y0) / u), (double)((y1 - p1.y) / u));
        break;
    }
    sim_view_as(w, was);
}

static void ride_check(Run *r, long t)
{
    World *w = &r->sim->world;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        s32 port = e->fighter.port;
        if (e->kind != SM_KIND_FIGHTER || port < 0 || port >= MAXP) continue;
        const GameModule *gm = entity_game(w, e);
        bool ground = e->situation == SM_GROUND && !(gm->reviving && gm->reviving(w, e));   // (a revival platform isn't a floor)
        s32 hf = 0, hl = gm->xg && gm->xg->ledge_held ? gm->xg->ledge_held(w, e, &hf) : -1;
        if (hl >= 0) {
            GameId was0 = sim_view_ent(w, e);
            Stage hs = world_stage_view(w);
            if (hl < hs.nlines) {
                Vec2 lp = stage_line_end(&hs, hl, hf < 0), off = { e->posture.pos.x - lp.x, e->posture.pos.y - lp.y };
                f32 u0 = 1.0F / scale_of(w, e);
                if (r->held_line[i] == hl && ++r->held_for[i] > 40 && (hs.objects[hs.lines[hl].object].vel.x != 0.0F || hs.objects[hs.lines[hl].object].vel.y != 0.0F)) {
                    f32 d = (sm_absf(off.x - r->held_off[i].x) + sm_absf(off.y - r->held_off[i].y)) / u0;
                    r->l_ticks[port]++;
                    if (d > r->l_max[port]) r->l_max[port] = d;
                    if (d > 0.05F) {
                        r->l_bad[port]++;
                        if (getenv("XG_VERBOSE") && r->l_bad[port] <= 3)
                            fprintf(stderr, "ride: t%ld %s on ledge %d slid %g from it (state %d, ledge at %g %g, it at %g %g)\n", t, r->o->name[port], hl,
                                    (double)d, e->sm.id, (double)lp.x, (double)lp.y, (double)e->posture.pos.x, (double)e->posture.pos.y);
                    }
                } else if (r->held_line[i] != hl) {
                    r->held_for[i] = 0;
                }
                r->held_off[i] = off;
            }
            sim_view_as(w, was0);
        }
        r->held_line[i] = hl;
        if (e->situation == SM_AIR && hl < 0) tunnel_check(r, t, i, e);
        s32 l = e->coll.floor_line;
        bool idle = ground && idle_state(e) && e->fighter.hitlag <= 0;
        r->idle_for[i] = idle && l == r->line_was[i] ? r->idle_for[i] + 1 : 0;
        r->line_was[i] = ground ? l : -1;
        if (!ground) continue;
        r->g_ticks[port]++;
        GameId was = sim_view_ent(w, e);
        Stage st = world_stage_view(w);
        const StageView *sv = world_view_for(w, e->game);
        f32 k = sv ? sv->k : 1.0F, u = 1.0F / scale_of(w, e);   // stage units -> its; canonical -> its
        if (l < 0 || l >= st.nlines || !stage_line_on(&st, l)) {
            r->g_absent[port]++;
            if (getenv("XG_VERBOSE") && r->g_absent[port] <= 3) fprintf(stderr, "ride: t%ld %s grounded on absent line %d\n", t, r->o->name[port], l);
        } else {
            f32 dist = 0.0F;
            Vec2 pos = { e->posture.pos.x, e->posture.pos.y };
            if (env_floor_project(w, l, pos, &dist, NULL, NULL) && sm_absf(dist) > 0.5F * u) {
                r->g_off[port]++;
                if (sm_absf(dist) / u > r->g_off_max[port]) r->g_off_max[port] = sm_absf(dist) / u;
                if (getenv("XG_VERBOSE") && (r->g_off[port] <= 3 || sm_absf(dist) > 5.0F * u))
                    fprintf(stderr, "ride: t%ld %s %g off line %d\n", t, r->o->name[port], (double)(dist / u), l);
            }
            s32 ob = st.lines[l].object;
            // (not while another fighter is close enough to push it: the push isn't the floor's)
            bool near = false;
            for (s32 j = 0; j < w->nentities && !near; j++) {
                const Entity *o = &w->entities[j];
                if (j == i || o->kind != SM_KIND_FIGHTER) continue;
                f32 dx = o->posture.pos.x * scale_of(w, o) - e->posture.pos.x * scale_of(w, e);
                f32 dy = o->posture.pos.y * scale_of(w, o) - e->posture.pos.y * scale_of(w, e);
                near = sm_absf(dx) < 16.0F && sm_absf(dy) < 20.0F;
            }
            if (r->idle_for[i] > 20 && !near && ob >= 0 && ob < SM_STAGE_OBJ_CAP) {
                StageObject po = s_prev_obj[ob];
                po.offset = (Vec2){ po.offset.x * k, po.offset.y * k };
                Vec2 p0 = { s_prev_pos[i].x, s_prev_pos[i].y };
                Vec2 want = stage_obj_point(&st.objects[ob], obj_inverse(&po, p0));
                f32 err = sm_absf(want.x - pos.x) / u;
                r->c_ticks[port]++;
                if (err > r->c_max[port]) r->c_max[port] = err;
                if (err > 0.05F) {
                    r->c_bad[port]++;
                    if (getenv("XG_VERBOSE") && r->c_bad[port] <= 5)
                        fprintf(stderr, "ride: t%ld %s line %d off by %g (moved %g, floor %g)\n", t, r->o->name[port], l, (double)err,
                                (double)((pos.x - p0.x) / u), (double)((want.x - p0.x) / u));
                }
            }
        }
        sim_view_as(w, was);
    }
}

// Knockback against the victim game's formula on the XHit (crossgame.md §7 "victim rule"), for each
// cross-game hit whose victim is launched this tick: each game's own (SSB64's ftParamGetCommonKnockback,
// Melee's ftColl_80079AB0, Brawl's notifyEventCollisionHit2nd, Smash 4's and Ultimate's formulas) through
// its exported accessor, from the percent before the hit.
static void kb_check(Run *r, long t, const f32 *pct_before)
{
    World *w = &r->sim->world;
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *ev = &w->hitlog.ev[k];
        if (ev->kind != SM_HEV_HIT || ev->xg < 0 || ev->victim < 0 || ev->attacker < 0) continue;
        const Entity *vic = &w->entities[ev->victim];
        if (w->entities[ev->attacker].game == vic->game) continue;
        const XHit *x = xg_get(w, ev->xg);
        if (!x) continue;
        // the DAMAGE event on this victim (the strongest hit wins; one attacker here)
        const HitEvent *dm = NULL;
        for (u32 j = 0; j < w->hitlog.n; j++)
            if (w->hitlog.ev[j].kind == SM_HEV_DAMAGE && w->hitlog.ev[j].victim == ev->victim) dm = &w->hitlog.ev[j];
        if (!dm) continue;
        f32 p0 = pct_before[ev->victim], want, got;
        if (vic->game == SM_GAME_SSB64) {
            // the raw knockback before crouch and armour: the event's x.ssb64.knockback_raw. A state with its
            // own damage multiplier (a downed or held fighter: ftParamGetCapturedDamage) changed the d the
            // formula took; the accessor assumes a plain hit
            if (dm->damage != (f32)(s32)(x->damage + 0.999F)) continue;
            memcpy(&got, &dm->game[SSB64_EV_KB_RAW], 4);
            want = ssb64_xg_knockback(w, vic, x, p0);
        } else if (vic->game == SM_GAME_SM4SH) {
            got = dm->knockback;
            want = sm4sh_xg_knockback(w, (Entity *)vic, x, p0);
        } else if (vic->game == SM_GAME_ULTIMATE) {
            got = dm->knockback;
            want = ult_xg_knockback(w, (Entity *)vic, x, p0);
        } else if (vic->game == SM_GAME_BRAWL) {
            Hitbox hb;
            brawl_xg_decode(x, &hb);
            want = brawl_knockback(w, vic, p0 + x->damage, x->kb_damage, &hb);
            got = dm->knockback;
        } else {
            // Melee: the raw knockback before its reaction's multipliers (crouch, charge): the event's
            // x.melee.knockback_raw, from ftColl_80079AB0 at the percent before plus the damage
            f32 bits;
            memcpy(&bits, &dm->game[MELEE_EV_KB_RAW], 4);
            got = bits;
            want = melee_knockback_at(w, vic, x->kbg, x->wkb, x->bkb, x->kb_damage, p0, x->damage);
        }
        r->kb_checked++;
        f32 err = got > want ? got - want : want - got;
        f32 rel = want != 0.0F ? err / want : err;
        if (rel > r->kb_worst) r->kb_worst = rel;
        if (rel > 0.0001F) {
            r->kb_bad++;
            fail(r, "cross-game knockback differs from the victim game's formula (rel %g)", t, ev->victim, rel);
        }
    }
}

// XG_XHIT_LOG=1: one stderr line per cross-game contact of the tick as the boundary handed it over (after the per-pair
// multipliers, sm_xhit.c): the numbers the victim's game took in, and the victim's shield health after the tick.
static void xhit_log(Run *r, long t)
{
    World *w = &r->sim->world;
    for (u32 k = 0; k < w->xhits.n; k++) {
        const XHit *x = &w->xhits.h[k];
        if (x->contact != SM_XC_HIT && x->contact != SM_XC_SHIELD) continue;
        if (x->attacker < 0 || x->target < 0 || w->entities[x->attacker].game == w->entities[x->target].game) continue;
        const Entity *v = &w->entities[x->target];
        fprintf(stderr, "xhit t%ld %u->%u %s damage %g kb_damage %g kbg %g bkb %g wkb %g hitlag %d hitlag_mul %g shield_damage %g | victim shield %g\n", t,
                x->game, v->game, x->contact == SM_XC_HIT ? "hit" : "shield", (double)x->damage, (double)x->kb_damage, (double)x->kbg,
                (double)x->bkb, (double)x->wkb, x->hitlag, (double)x->hitlag_mul, (double)x->shield_damage, (double)v->hit.shield.health);
    }
}

static void write(const Sim *s, long t, FILE *out, void *user)
{
    Run *r = user;
    const World *w = &s->world;
    fprintf(out, "{\"tick\":%ld,\"fighters\":[", t);
    bool first = true;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER) continue;
        s32 port = e->fighter.port;
        fprintf(out, "%s{\"port\":%d,\"game\":%u,\"state\":%d,\"pos\":[%.9g,%.9g],\"facing\":%d,\"percent\":%.9g,\"hitlag\":%d,\"sit\":%d,\"stocks\":%d}",
                first ? "" : ",", port, e->game, e->sm.id, e->posture.pos.x, e->posture.pos.y, e->posture.facing, e->fighter.percent,
                e->fighter.hitlag, e->situation, port >= 0 && port < SM_MAX_PORTS ? w->rules.stocks[port] : -1);
        first = false;
    }
    fputs("],\"events\":[", out);
    for (u32 k = 0; k < w->hitlog.n; k++) {
        const HitEvent *ev = &w->hitlog.ev[k];
        fprintf(out, "%s[%u,%d,%d,%d,%.9g,%.9g,%d,%d]", k ? "," : "", ev->kind, ev->attacker, ev->victim, ev->xg, ev->damage,
                ev->knockback, ev->hitlag, ev->hitlag_attacker);
    }
    fputs("]}\n", out);
    (void)r;
}

static void rewind_(Sim *s, long t, void *user)
{
    (void)s, (void)t, (void)user;
}

// The harness steps with sim_step (raw inputs); pads go through the fighters' games (sim_step_pads),
// so prepare converts them itself: InputRaw per port.
static void prepare_pads(Sim *s, long t, void *user)
{
    Run *r = user;
    compute_pads(r, t);
    World *w = &s->world;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        const GameModule *g = entity_game(w, e);
        if (e->kind != SM_KIND_FIGHTER || !g->input_from_pad) continue;
        s32 port = e->fighter.port;
        g->input_from_pad(port >= 0 && port < MAXP ? &s_pads[port] : &(SmPad){ 0 }, sm_port_input_opts(w, port), &e->input.raw);
    }
}

// --- a match ---------------------------------------------------------------------------------------------

static MatchAssets *s_assets;

// A game's module (what a player of a fighter brings: GameModule.bodies).
static const GameModule *module_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return &kSSB64Game;
    case SM_GAME_MELEE: return &kMeleeGame;
    case SM_GAME_BRAWL: return &kBrawlGame;
    case SM_GAME_SM4SH: return &kSm4shGame;
    case SM_GAME_ULTIMATE: return &kUltGame;
    default: return NULL;
    }
}

static bool build_assets(const Opts *o)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = o->stage_game;
    k.stage = o->stage_idx;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 p = 0; p < o->np; p++) {
        // the fighter and the other bodies its game gives it (Nana, Luma, a form: sim_start_match spawns them)
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = o->kind[p];
        const GameModule *gm = module_of(o->game[p]);
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = gm && gm->bodies ? gm->bodies(o->kind[p], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 q = 0; q < nk; q++) {
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == o->game[p] && k.kinds[j] == kinds[q];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = o->game[p];
            k.kinds[k.nchars++] = kinds[q];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    s_assets = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!s_assets) {
        fprintf(stderr, "xgamesim: assets: %s\n", err);
        return false;
    }
    fprintf(stderr, "xgamesim: assets built in %.0f ms, hash %016llx\n", ms, (unsigned long long)hash);
    return true;
}

static int run_match(const Opts *o, const HarnessOpts *ho, u32 seed, bool mirror, bool swap, FILE *out, Run *r)
{
    static Sim sim;
    memset(r, 0, sizeof *r);
    r->o = o;
    r->sim = &sim;
    r->seed = seed;
    r->mirror = mirror;
    for (s32 i = 0; i < MAXP; i++) r->port_of[i] = i;
    if (swap && o->np == 2) r->port_of[0] = 1, r->port_of[1] = 0;
    sim_init(&sim, s_assets, seed, SM_MAX_ENTITIES);
    SimSlot slots[MAXP];
    for (s32 i = 0; i < o->np; i++) {
        s32 chr = asset_char_for(s_assets, o->game[i], o->kind[i]);
        if (chr < 0) {
            fprintf(stderr, "xgamesim: fighter %s not in the assets\n", o->name[i]);
            return 2;
        }
        slots[i] = (SimSlot){ (CharId)chr, r->port_of[i] };
    }
    // the fighters take entity slots in port order (sim_start_match's order is the slots')
    if (swap && o->np == 2) {
        SimSlot t = slots[0];
        slots[0] = slots[1];
        slots[1] = t;
    }
    if (!sim_start_match(&sim, slots, o->np)) {
        fprintf(stderr, "xgamesim: the match didn't start\n");
        return 2;
    }
    sim_rules_enable(&sim, o->stocks);
    if (o->tiebreak) sim_set_tiebreak(&sim, o->tiebreak, o->tiebreak_seed ^ seed);
    sim.world.rules.xg_hitlag = o->hitlag_rule;
    sim.world.rules.xg_ledge_trump = o->trump_rule;
    sim.world.rules.xg_size = o->size_rule;
    sim.world.rules.xg_grab_priority = o->grab_rule;
    put_canaries(&sim.world, r);
    HarnessHooks h = { prepare_pads, rewind_, write, r };
    // the checks run on the plain timeline: a wrapper around write sees every tick once
    static f32 pct[SM_MAX_ENTITIES];
    (void)pct;
    int rc = harness_run(&sim, &h, ho, o->ticks, out);
    return rc;
}

// Checks need the state after each tick: a second, plain pass (no rollbacks) with them on.
static void checked_pass(const Opts *o, u32 seed, bool mirror, bool swap, Run *r, FILE *out)
{
    static Sim sim;
    memset(r, 0, sizeof *r);
    r->o = o;
    r->sim = &sim;
    r->seed = seed;
    r->mirror = mirror;
    for (s32 i = 0; i < MAXP; i++) r->port_of[i] = i;
    if (swap && o->np == 2) r->port_of[0] = 1, r->port_of[1] = 0;
    sim_init(&sim, s_assets, seed, SM_MAX_ENTITIES);
    SimSlot slots[MAXP];
    for (s32 i = 0; i < o->np; i++) slots[i] = (SimSlot){ (CharId)asset_char_for(s_assets, o->game[i], o->kind[i]), r->port_of[i] };
    if (swap && o->np == 2) {
        SimSlot t = slots[0];
        slots[0] = slots[1];
        slots[1] = t;
    }
    sim_start_match(&sim, slots, o->np);
    memset(&sim.xg_diag, 0, sizeof sim.xg_diag);
    sim_rules_enable(&sim, o->stocks);
    if (o->tiebreak) sim_set_tiebreak(&sim, o->tiebreak, o->tiebreak_seed ^ seed);
    sim.world.rules.xg_hitlag = o->hitlag_rule;
    sim.world.rules.xg_ledge_trump = o->trump_rule;
    sim.world.rules.xg_size = o->size_rule;
    sim.world.rules.xg_grab_priority = o->grab_rule;
    put_canaries(&sim.world, r);
    f32 pct[SM_MAX_ENTITIES];
    s32 stocks0[SM_MAX_PORTS];
    for (s32 p = 0; p < SM_MAX_PORTS; p++) stocks0[p] = sim.world.rules.stocks[p];
    for (long t = 0; t < o->ticks; t++) {
        for (s32 i = 0; i < sim.world.nentities; i++) pct[i] = sim.world.entities[i].fighter.percent;
        prepare_pads(&sim, t, r);
        memcpy(s_prev_obj, sim.world.stage.obj, sizeof s_prev_obj);
        for (s32 i = 0; i < sim.world.nentities; i++) s_prev_pos[i] = sim.world.entities[i].posture.pos;
        s32 st_before[SM_MAX_PORTS];
        for (s32 p = 0; p < SM_MAX_PORTS; p++) st_before[p] = sim.world.rules.stocks[p];
        sim_step(&sim, NULL);
        check(r, t);
        ride_check(r, t);
        if (getenv("XG_VERBOSE") && o->stage_game == SM_GAME_MELEE) {
            // Kongo Jungle's logs: how long each floats (stood on, it sinks sooner: melee_ground_contact)
            static long float_from[16];
            static u8 floating[16];
            MeleeGrFloat fl[8];
            s32 nf = melee_ground_floats(&sim.world, fl, 8);
            if (t == 0) memset(floating, 0, sizeof floating);
            // the bridge's planks: their swing, summed (a landing kicks the plank under it)
            static double swing;
            MeleeGrLocal lc[32];
            s32 nl = melee_ground_gobj_locals(&sim.world, 10, lc, 15);
            if (t == 0) swing = 0.0;
            for (s32 k = 0; k < nl; k++) swing += sm_absf(lc[k].rx - 0.0F);
            if (nl && t == o->ticks - 1) fprintf(stderr, "kongo: planks' mean |angle| %.5f\n", swing / (double)(o->ticks * nl));
            for (s32 k = 0; k < nf; k++) {
                s32 m = fl[k].map & 15;
                if (fl[k].set == -1 && !floating[m]) floating[m] = 1, float_from[m] = t;
                if (fl[k].set == 1 && floating[m]) {
                    fprintf(stderr, "kongo: log %d floated %ld ticks (t%ld)\n", fl[k].map, t - float_from[m], t);
                    floating[m] = 0;
                }
            }
        }
        for (s32 p = 0; p < o->np && p < MAXP; p++)
            if (sim.world.rules.stocks[p] < st_before[p]) {
                if (r->ko_n[p] < 4) r->ko_tick[p][r->ko_n[p]] = t;
                r->ko_n[p]++;
            }
        if (o->kb_check) kb_check(r, t, pct);
        if (getenv("XG_XHIT_LOG")) xhit_log(r, t);
        if (out) write(&sim, t, out, r);
        bool over = false;
        for (s32 p = 0; p < o->np; p++) over |= sim.world.rules.out[p] != 0;
        if (over) break;
    }
    for (s32 p = 0; p < SM_MAX_PORTS; p++) r->kos += stocks0[p] - sim.world.rules.stocks[p];
    r->whiffs = (long)sim.xg_diag.whiffs;
    r->deferred = (long)sim.xg_diag.deferred;
    // xgame.grab_priority: GRAB WINS never whiffs nor lets the victim's hit through, HIT WINS keeps no hit for
    // later, BOTH never whiffs
    u8 gr = o->grab_rule;
    if ((gr == SM_XG_GRAB_WINS && (r->whiffs || r->deferred)) || (gr == SM_XG_GRAB_HIT_WINS && r->deferred) ||
        (gr == SM_XG_GRAB_BOTH && r->whiffs))
        fail(r, "grab priority rule broken (%g)", o->ticks, -1, (double)gr);
}

static bool parse_p(Opts *o, const char *s)
{
    if (o->np >= MAXP_ARGS) return false;
    const char *c = strchr(s, ':');
    if (!c) return false;
    char g[16];
    size_t n = (size_t)(c - s) < sizeof g - 1 ? (size_t)(c - s) : sizeof g - 1;
    memcpy(g, s, n);
    g[n] = 0;
    const char *f = c + 1;
    s32 i = o->np;
    snprintf(o->name[i], sizeof o->name[i], "%s", s);
    o->kind[i] = -1;
    if (!strcmp(g, "melee")) {
        o->game[i] = SM_GAME_MELEE;
        o->kind[i] = melee_kind_from_name(f);
    } else if (!strcmp(g, "brawl")) {
        o->game[i] = SM_GAME_BRAWL;
        for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
            if (!strcmp(kBrawlFighters[k].name, f)) o->kind[i] = kBrawlFighters[k].kind;
    } else if (!strcmp(g, "ssb64")) {
        o->game[i] = SM_GAME_SSB64;
        for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
            if (!strcmp(kSSB64Chars[k].name, f)) o->kind[i] = k;
    } else if (!strcmp(g, "sm4sh")) {
        o->game[i] = SM_GAME_SM4SH;
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], f)) o->kind[i] = k;
    } else if (!strcmp(g, "ultimate")) {
        o->game[i] = SM_GAME_ULTIMATE;
        for (s32 k = 0; k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], f)) o->kind[i] = k;
    } else {
        return false;
    }
    if (o->kind[i] < 0) return false;
    o->np++;
    return true;
}

static const char *const kSSB64GrNames[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie" };

// GAME:NAME -> the MatchKey's stage game and index.
static bool parse_stage(Opts *o, const char *s)
{
    const char *c = strchr(s, ':');
    if (!c) return false;
    size_t n = (size_t)(c - s);
    const char *name = c + 1;
    o->stage = name;
    o->stage_idx = -1;
    if (n == 5 && !strncmp(s, "ssb64", n)) {
        o->stage_game = SM_GAME_SSB64;
        for (s32 i = 0; i < SM_ARRAY_COUNT(kSSB64GrNames); i++)
            if (!strcmp(kSSB64GrNames[i], name)) o->stage_idx = SSB64_GR_CASTLE + i;
    } else if (n == 5 && !strncmp(s, "melee", n)) {
        o->stage_game = SM_GAME_MELEE;
        for (s32 i = 0; i < MATCH_MELEE_STAGES; i++)
            if (!strcmp(match_melee_stage(i), name)) o->stage_idx = i;
    } else if (n == 5 && !strncmp(s, "brawl", n)) {
        o->stage_game = SM_GAME_BRAWL;
        for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
            if (!strcmp(match_brawl_stage(i), name)) o->stage_idx = i;
    } else if (n == 5 && !strncmp(s, "sm4sh", n)) {
        o->stage_game = SM_GAME_SM4SH;
        for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++)
            if (!strcmp(match_sm4sh_stage(i), name)) o->stage_idx = i;
    } else if (n == 8 && !strncmp(s, "ultimate", n)) {
        o->stage_game = SM_GAME_ULTIMATE;
        for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
            if (!strcmp(match_ult_stage(i), name)) o->stage_idx = i;
    } else {
        return false;
    }
    return o->stage_idx >= 0;
}

static u32 mgame_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return MGAME_SSB64;
    case SM_GAME_MELEE: return MGAME_MELEE;
    case SM_GAME_BRAWL: return MGAME_BRAWL;
    case SM_GAME_SM4SH: return MGAME_SM4SH;
    case SM_GAME_ULTIMATE: return MGAME_ULTIMATE;
    default: return MGAME_ULTIMATE;
    }
}


// The hit check's borrowings (xgamesim_hits.h).
bool xgamesim_fighter(const char *name, s32 *game, s32 *kind)
{
    Opts q;
    memset(&q, 0, sizeof q);
    if (!parse_p(&q, name)) return false;
    *game = q.game[0], *kind = q.kind[0];
    return true;
}

bool xgamesim_stage(const char *name, s32 *stage_game, s32 *stage_idx)
{
    Opts q;
    memset(&q, 0, sizeof q);
    if (!parse_stage(&q, name)) return false;
    *stage_game = q.stage_game, *stage_idx = q.stage_idx;
    return true;
}

u32 xgamesim_mgame(s32 game) { return mgame_of(game); }

// --- the standing check (--stand) -------------------------------------------------------------------------------------
// Can every game's fighters stand where the stage's own game's fighters stand? For one stage (--stage) or every stage
// the stage select offers (--stand-list data/stage_select.toml): sample points on each of the stage's floors (as the
// stage's own game sees them: each floor line's middle, and its quarters when it is long), then, one fighter alone per
// match, put the stage game's fighter (the native one, the first --p of its game, else Mario) 8 canonical units above
// each point in turn and let it fall and settle; then one fighter of each other game the same way at the same ticks
// (the stage's moving parts are where they were for the native one). A sample passes for a fighter when, 60 and 100
// ticks after it was put there, it is grounded, idle (its game's Wait or crouch), within 2 units of the height the
// native fighter settled at, and (on a floor that doesn't move) hasn't slid more than half a unit between the two
// looks. A fighter that was hit in between (a stage hazard) makes the sample inconclusive for it. Each failure prints
// one line `stand: FAIL stage surface fighter reason`; the exit status is nonzero when any fighter failed where the
// native one stood. docs/PORTING.md "The standing check".
#define STAND_SAMPLES 28
#define STAND_PERIOD 110   // ticks per sample
#define STAND_LOOK_A 60
#define STAND_LOOK_B 100
#define STAND_DROP 8.0F    // canonical units above the point
// Above a moving floor's point: a floaty fighter's longer fall from 8 let a cloud's end pass under it first (Ultimate's Kirby
// beside Randall, melee:story), a miss of the sample, not of the fighter. Kept above the place's snap to a floor (sm_split.c
// SPLIT_GROUND_UP / _DOWN, 3 either way): the fighter still falls and lands.
#define STAND_DROP_MOVING 4.0F
#define STAND_DROP_MIN 3.5F    // the least drop: from 3 the place snaps the fighter onto the floor (sm_split.c floor_near)

static const char *const kStandGameNames[SM_GAME_COUNT] = { "?", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

typedef struct StandLook {
    u8 ok, ground, idle, hit, placed;
    s32 line, state;
    s32 orig;              // the stage's own line it stands on (its view's line_orig), -1 none
    f32 x, y;              // canonical
} StandLook;

typedef struct StandSample {
    s32 line;              // the native view's floor line
    f32 frac;              // where along it
    bool on;               // the line was there at the sample's tick (native run)
    bool covered;          // another floor over the point: left out
    bool low;              // a ceiling close over it: put on the floor, not dropped
    f32 drop;              // how far over it the fighter is put (canonical)
    bool moving;
    f32 px, py;            // the point (canonical), from the native run
    StandLook a[SM_GAME_COUNT], b[SM_GAME_COUNT];
} StandSample;

typedef struct StandFighter { s32 game, kind; char name[40]; } StandFighter;

static s32 stand_line_sample_list(const Stage *st, f32 u, StandSample *out, s32 cap)
{
    s32 n = 0;
    for (s32 l = 0; l < stage_nlines_own(st) && n < cap; l++) {
        if (st->lines[l].kind != SM_LINE_FLOOR) continue;
        Vec2 a = stage_line_p0(st, l), b = stage_line_p1(st, l);
        f32 len = sm_absf(b.x - a.x) / u;   // canonical
        if (len < 8.0F) continue;   // (a sliver: a step, a slope's end)
        static const f32 kMid[] = { 0.5F }, kLong[] = { 0.5F, 0.2F, 0.8F };
        const f32 *fr = len > 90.0F ? kLong : kMid;
        s32 nf = len > 90.0F ? 3 : 1;
        for (s32 k = 0; k < nf && n < cap; k++) out[n++] = (StandSample){ .line = l, .frac = fr[k] };
    }
    return n;
}

static bool stand_view_line_point(World *w, s32 l, f32 frac, f32 *x, f32 *y, bool *moving)
{
    Stage st = world_stage_view(w);
    if (l < 0 || l >= st.nlines || !stage_line_on(&st, l)) return false;
    Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
    f32 px = a.x + (b.x - a.x) * frac, dist = 0.0F;
    if (!env_floor_project(w, l, (Vec2){ px, (a.y + b.y) * 0.5F }, &dist, NULL, NULL)) return false;
    *x = px;
    *y = (a.y + b.y) * 0.5F + dist;
    *moving = line_moving(&st, l);
    return true;
}

// The room over a point: the lowest ceiling above it (its height less the point's; a large number when none is near), or with
// `floors` the lowest solid floor above it instead (not the sampled one).
static f32 stand_headroom(World *w, f32 x, f32 y, bool floors)
{
    Stage st = world_stage_view(w);
    f32 best = 1e9F;
    for (s32 l = 0; l < stage_nlines_own(&st); l++) {
        u8 want = floors ? SM_LINE_FLOOR : SM_LINE_CEIL;
        if (st.lines[l].kind != want || !stage_line_on(&st, l) || (floors && (world_line_flags(w, &st, l, 0) & SM_SURF_PASS))) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
        if (a.x > b.x) { Vec2 c = a; a = b; b = c; }
        if (x < a.x || x > b.x || b.x - a.x < 1e-6F) continue;
        f32 cy = a.y + (b.y - a.y) * ((x - a.x) / (b.x - a.x)) - y;
        if (cy > (floors ? 0.5F : 0.0F) && cy < best) best = cy;
    }
    return best;
}

static void stand_look(World *w, Entity *e, StandLook *lk, f32 pct0)
{
    const GameModule *gm = entity_game(w, e);
    f32 s = scale_of(w, e);
    lk->ok = 1;
    lk->ground = e->situation == SM_GROUND && !(gm->reviving && gm->reviving(w, e));
    lk->idle = idle_state(e);
    lk->hit = e->fighter.percent != pct0;
    lk->line = e->coll.floor_line;
    const StageView *sv = world_view_for(w, e->game);
    lk->orig = lk->line < 0 ? -1 : sv && sv->line_orig ? sv->line_orig[lk->line] : lk->line;
    lk->state = e->sm.id;
    lk->x = e->posture.pos.x * s;
    lk->y = e->posture.pos.y * s;
}

// One fighter's run over the samples. A shadow match runs with the fighter left at its start; at each sample's tick its
// state is copied into a second match, where the fighter is put above the point and watched (so a fall or a KO at one
// sample doesn't carry into the next, and every fighter meets the stage's moving parts where the native one did).
// native: choose each sample's point from its own view of the stage (a point under another floor is left out).
static Entity *stand_body(World *w)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == 0) return &w->entities[i];
    return NULL;
}

static bool stand_start(Sim *sim, CharId chr)
{
    sim_init(sim, s_assets, 1, SM_MAX_ENTITIES);
    SimSlot slot = { chr, 0 };
    return sim_start_match(sim, &slot, 1) && stand_body(&sim->world);
}

// The native run's stage state where each sample starts, and its gameplay RNG at every watched tick: the others' runs start
// each sample from that stage and draw the same numbers, so a stage that moves at random (Melee's Corneria, whose draws
// each game's fighters would shift differently) moves as it did for the native fighter, while what the stage does in
// answer to the fighter standing on it (Hanenbow's leaves bending) stays the fighter's own.
static StageState s_stand_stage[STAND_SAMPLES];
static Rng s_stand_rng[STAND_SAMPLES][STAND_LOOK_B + 1];

static bool stand_run(const StandFighter *f, StandSample *sm, s32 n, bool native)
{
    static Sim shadow, test;
    static u8 *snap;
    static size_t snap_cap;
    s32 chr = asset_char_for(s_assets, f->game, f->kind);
    if (chr < 0 || !stand_start(&shadow, (CharId)chr) || !stand_start(&test, (CharId)chr)) return false;
    size_t need = sim_state_size(&shadow);
    if (need > snap_cap) snap = realloc(snap, need), snap_cap = need;
    const s32 g = f->game;
    const SmPad idle = { 0 };
    for (long t = 0; t < 30; t++) sim_step_pads(&shadow, &idle, 1);
    for (s32 si = 0; si < n; si++) {
        StandSample *s = &sm[si];
        World *w = &test.world;
        sim_save(&shadow, snap);
        sim_load(&test, snap);
        Entity *e = stand_body(w);
        f32 sc = scale_of(w, e);
        if (native) {
            GameId was = sim_view_ent(w, e);
            f32 x = 0.0F, y = 0.0F, below = 0.0F;
            bool mv = false;
            s->on = stand_view_line_point(w, s->line, s->frac, &x, &y, &mv);
            // (the first floor under the drop must be the sampled one)
            if (s->on && env_floor_below(w, (Vec2){ x, y + STAND_DROP / sc }, &below) != s->line) s->on = false, s->covered = true;
            // (under a low ceiling the fighter is put on the floor instead of above it: a drop would start inside the ceiling for
            // the taller fighters)
            s->low = s->on && stand_headroom(w, x, y, false) * sc < STAND_DROP + 30.0F;
            // (under a solid floor the drop is lower, its body's middle kept under that floor: dropped from 8 into Kalos's V of two
            // slopes 15 apart, Brawl's fighter had its middle over the upper slope and its push-out put it on top (brawl_env.c, claim
            // brawl.env.floor-pushout), a place no fall would take it. Not under STAND_DROP_MIN: a drop the place snaps to the floor
            // isn't a fall, and where no fall keeps the middle under (a room under 13.5) the drop stays as it was)
            s->drop = s->on ? stand_headroom(w, x, y, true) * sc - 10.0F : STAND_DROP;
            if (s->drop > STAND_DROP || s->drop < STAND_DROP_MIN) s->drop = STAND_DROP;
            sim_view_as(w, was);
            s->px = x * sc, s->py = y * sc, s->moving = mv;
        }
        if (s->on) {
            // (the native run's stage before the place: a stage that moves at random (Corneria's Great Fox) is elsewhere in this
            // fighter's own shadow, and a fighter put on a floor there was carried from it by the floor's jump to the native's place)
            if (native) s_stand_stage[si] = w->stage;
            else w->stage = s_stand_stage[si];
            s->a[g].placed = sim_place_body(&test, e, s->px / sc, (s->py + (s->low ? 0.5F : s->moving && s->drop > STAND_DROP_MOVING ? STAND_DROP_MOVING : s->drop)) / sc, 1);
            f32 pct0 = e->fighter.percent;
            if (getenv("XG_STAND_TRACE") && atoi(getenv("XG_STAND_TRACE")) == si)
                fprintf(stderr, "trace s%d %s k0 placed sit %d line %d pos (%.3f, %.3f)\n", (int)si, f->name, (int)e->situation, (int)e->coll.floor_line,
                        (double)e->posture.pos.x, (double)e->posture.pos.y);
            if (getenv("XG_STAND_TRACE") && atoi(getenv("XG_STAND_TRACE")) == si) {
                GameId was = sim_view_ent(w, e);
                Stage st = world_stage_view(w);
                f32 x = s->px / sc;
                for (s32 l = 0; l < stage_nlines_own(&st); l++) {
                    if (st.lines[l].kind != SM_LINE_FLOOR) continue;
                    Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
                    if ((x < a.x && x < b.x) || (x > a.x && x > b.x)) continue;
                    const StageObject *ob = &st.objects[st.lines[l].object];
                    fprintf(stderr, "floor %s line %d (%.2f %.2f)-(%.2f %.2f) obj %d flags %x lin %g %g %g %g base (%.2f %.2f)-(%.2f %.2f)\n", f->name, (int)l, (double)a.x, (double)a.y, (double)b.x,
                            (double)b.y, (int)st.lines[l].object, ob->flags, (double)ob->lin[0], (double)ob->lin[1], (double)ob->lin[2], (double)ob->lin[3],
                            (double)st.verts[st.lines[l].v0].pos.x, (double)st.verts[st.lines[l].v0].pos.y, (double)st.verts[st.lines[l].v0 + 1].pos.x, (double)st.verts[st.lines[l].v0 + 1].pos.y);
                }
                sim_view_as(w, was);
            }
            for (s32 k = 1; k <= STAND_LOOK_B && s->a[g].placed; k++) {
                if (native) s_stand_rng[si][k] = w->rng;
                else w->rng = s_stand_rng[si][k];
                sim_step_pads(&test, &idle, 1);
                e = stand_body(w);
                if (!e) break;
                if (getenv("XG_STAND_TRACE") && atoi(getenv("XG_STAND_TRACE")) == si && k <= 100) {
                    // (and where the sampled line is now, as this fighter's game sees it: a moving floor's ends)
                    GameId was = sim_view_ent(w, e);
                    Stage st = world_stage_view(w);
                    Vec2 la = { 0.0F, 0.0F }, lb = { 0.0F, 0.0F };
                    const StageView *sv = world_view_for(w, e->game);
                    s32 vl = -1;
                    for (s32 l = 0; l < st.nlines && vl < 0; l++)
                        if ((sv && sv->line_orig ? sv->line_orig[l] : l) == s->line) vl = l;
                    if (vl >= 0) la = stage_line_p0(&st, vl), lb = stage_line_p1(&st, vl);
                    sim_view_as(w, was);
                    fprintf(stderr, "trace s%d %s k%d st %d sit %d line %d pos (%.3f, %.3f) canon (%.3f, %.3f) sampled line %d (%.2f %.2f)-(%.2f %.2f)\n", (int)si, f->name,
                            (int)k, (int)e->sm.id, (int)e->situation, (int)e->coll.floor_line, (double)e->posture.pos.x, (double)e->posture.pos.y,
                            (double)(e->posture.pos.x * sc), (double)(e->posture.pos.y * sc), (int)vl, (double)la.x, (double)la.y, (double)lb.x, (double)lb.y);
                }
                if (k == STAND_LOOK_A) stand_look(w, e, &s->a[g], pct0);
                if (k == STAND_LOOK_B) stand_look(w, e, &s->b[g], pct0);
            }
        }
        for (long t = 0; t < STAND_PERIOD; t++) sim_step_pads(&shadow, &idle, 1);
    }
    return true;
}

// The failures known and accepted (--stand-known FILE): one per line, "<stage key> <stage line> <fighter game>" (the
// stage key as stage_select.toml writes it), then a reason; '#' starts a comment. A failure matching one is reported as
// KNOWN and doesn't count.
#define STAND_KNOWN_MAX 64
static struct { char stage[64]; s32 line; char game[16]; } s_known[STAND_KNOWN_MAX];
static s32 s_nknown;

static bool stand_load_known(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char ln[512];
    while (fgets(ln, sizeof ln, f) && s_nknown < STAND_KNOWN_MAX) {
        if (ln[0] == '#' || ln[0] == '\n') continue;
        if (sscanf(ln, "%63s %d %15s", s_known[s_nknown].stage, &s_known[s_nknown].line, s_known[s_nknown].game) == 3) s_nknown++;
    }
    fclose(f);
    return true;
}

static bool stand_known(const char *stage, s32 line, s32 game)
{
    for (s32 i = 0; i < s_nknown; i++)
        if (!strcmp(s_known[i].stage, stage) && s_known[i].line == line && !strcmp(s_known[i].game, kStandGameNames[game])) return true;
    return false;
}

static const char *const kStandGame[SM_GAME_COUNT] = { "?", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

static const char *stand_why(const StandLook *a, const StandLook *b, const StandLook *na, const StandLook *nb, bool moving, bool native)
{
    static char why[160];
    if (!a->placed) return "not placed";
    if (!a->ground && !b->ground) return "never stood (fell through or off)";
    if (!b->ground) return "left the floor while standing";
    if (!a->ground) return "landed late (still in the air 60 ticks on)";
    if (!b->idle) {
        snprintf(why, sizeof why, "not idle (state %d)", (int)b->state);
        return why;
    }
    // (another floor than the native fighter's: not the same stage line and not at its height, a floor of the same chain at a
    // joint being the same floor)
    if (!native && na->ground && a->orig != na->orig && sm_absf(a->y - na->y) > 2.0F) {
        snprintf(why, sizeof why, "on another floor (line %d at %.2f; the native fighter's line %d at %.2f)", (int)a->orig, (double)a->y,
                 (int)na->orig, (double)na->y);
        return why;
    }
    f32 slide = b->x - a->x, nslide = nb->x - na->x;
    if (!moving && sm_absf(slide) > 0.5F) {
        snprintf(why, sizeof why, "slid %.2f at rest", (double)slide);
        return why;
    }
    if (moving && !native && nb->ground && sm_absf(slide - nslide) > 2.0F) {
        snprintf(why, sizeof why, "rode the floor %.2f off the native fighter's %.2f", (double)slide, (double)nslide);
        return why;
    }
    return NULL;
}

// One stage. Returns the failures where the native fighter stood (-1: the stage couldn't be built).
static int stand_stage(s32 stage_game, s32 stage_idx, const char *label, const StandFighter *fs, s32 nf, s32 *native_bad)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = stage_game;
    k.stage = stage_idx;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < nf && k.nchars < MATCH_KEY_CHARS; i++) k.games[k.nchars] = fs[i].game, k.kinds[k.nchars++] = fs[i].kind;
    char err[256];
    u64 hash = 0;
    double ms = 0;
    if (s_assets) match_assets_free(s_assets), free(s_assets), s_assets = NULL;
    s_assets = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!s_assets) {
        printf("stand: %s: no assets (%s)\n", label, err);
        return -1;
    }
    static StandSample sm[STAND_SAMPLES];
    memset(sm, 0, sizeof sm);
    const StandFighter *nat = NULL;
    for (s32 i = 0; i < nf; i++)
        if (fs[i].game == stage_game) { nat = &fs[i]; break; }
    if (!nat) {
        printf("stand: %s: no fighter of the stage's game\n", label);
        return -1;
    }
    f32 u = 1.0F / sm_game_scale(s_assets, (GameId)stage_game, 0);
    s32 n = stand_line_sample_list(&s_assets->stage, u, sm, STAND_SAMPLES);
    stand_run(nat, sm, n, true);
    int bad = 0, nbad = 0, checked = 0, inconclusive = 0;
    for (s32 i = 0; i < n; i++) {
        StandSample *s = &sm[i];
        if (!s->on) continue;
        const char *why = stand_why(&s->a[stage_game], &s->b[stage_game], NULL, NULL, s->moving, true);
        if (s->a[stage_game].hit || s->b[stage_game].hit) why = NULL, inconclusive++;
        else if (!why && (s->moving ? s->a[stage_game].line != s->line : sm_absf(s->a[stage_game].y - s->py) > 2.0F))
            why = "stood on another floor than the sampled one";
        if (why) {
            printf("stand: NATIVE %s line %d (%.1f, %.1f) %s: %s\n", label, (int)s->line, (double)s->px, (double)s->py, nat->name, why);
            nbad++;
            s->on = false;   // (no reference for the others)
        }
    }
    for (s32 j = 0; j < nf; j++) {
        const StandFighter *f = &fs[j];
        if (f == nat || f->game == stage_game) continue;
        stand_run(f, sm, n, false);
        for (s32 i = 0; i < n; i++) {
            StandSample *s = &sm[i];
            if (!s->on) continue;
            const StandLook *a = &s->a[f->game], *b = &s->b[f->game];
            if (a->hit || b->hit) {
                inconclusive++;
                continue;
            }
            checked++;
            if (getenv("XG_VERBOSE"))
                printf("  s%d line %d (%.1f, %.1f) %s: A g%d i%d (%.2f, %.2f) st %d B g%d (%.2f, %.2f) st %d | native A (%.2f, %.2f) B (%.2f, %.2f)\n", (int)i,
                       (int)s->line, (double)s->px, (double)s->py, f->name, a->ground, a->idle, (double)a->x, (double)a->y, (int)a->state, b->ground,
                       (double)b->x, (double)b->y, (int)b->state, (double)s->a[stage_game].x, (double)s->a[stage_game].y, (double)s->b[stage_game].x,
                       (double)s->b[stage_game].y);
            const char *why = stand_why(a, b, &s->a[stage_game], &s->b[stage_game], s->moving, false);
            if (!why) continue;
            bool known = stand_known(label, s->line, f->game);
            if (!known) bad++;
            printf("stand: %s %s line %d (%.1f, %.1f)%s %s: %s\n", known ? "KNOWN" : "FAIL", label, (int)s->line, (double)s->px, (double)s->py,
                   s->moving ? " moving" : "", f->name, why);
        }
    }
    int covered = 0;
    for (s32 i = 0; i < n; i++) covered += sm[i].covered;
    printf("stand: %s: %d samples (%d under another floor), %d checks, %d failed, %d where the native fighter didn't stand, %d inconclusive (hit)\n",
           label, n, covered, checked, bad, nbad, inconclusive);
    if (native_bad) *native_bad += nbad;
    return bad;
}

static const char *stand_norm(const char *s, char *out, size_t n)
{
    size_t j = 0;
    for (; *s && j + 1 < n; s++)
        if ((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9')) out[j++] = *s;
        else if (*s >= 'A' && *s <= 'Z') out[j++] = (char)(*s - 'A' + 'a');
    out[j] = 0;
    return out;
}

// A stage_select.toml key ("melee:battle") -> its stage game (SmGame) and MatchKey stage; false when this build has no such stage.
static bool stand_key(const char *key, s32 *game, s32 *idx)
{
    const char *c = strchr(key, ':');
    if (!c) return false;
    s32 mg = -1;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (strlen(kManifestGameKeys[g]) == (size_t)(c - key) && !strncmp(kManifestGameKeys[g], key, (size_t)(c - key))) mg = g;
    if (mg < 0) return false;
    char want[PICKS_ID_MAX], have[PICKS_ID_MAX], id[PICKS_ID_MAX];
    stand_norm(c + 1, want, sizeof want);
    for (s32 gk = 0; gk < 256; gk++) {
        if (!picks_stage_id(mg, gk, id, sizeof id)) continue;
        if (strcmp(stand_norm(id, have, sizeof have), want)) continue;
        for (s32 g = 1; g < SM_GAME_COUNT; g++)
            if ((s32)mgame_of(g) == mg) *game = g;
        *idx = gk;
        return true;
    }
    return false;
}

int main(int argc, char **argv)
{
    Opts o;
    memset(&o, 0, sizeof o);
    parse_stage(&o, "melee:last");
    o.ticks = 3600;
    o.seed = 1;
    o.stocks = 4;
    HarnessOpts ho;
    memset(&ho, 0, sizeof ho);
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    u32 fuzz = 0;
    bool symmetry = false, dump_stage = false, stand = false;
    const char *stand_list = NULL;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--hits") || !strcmp(argv[i], "--defend") || !strcmp(argv[i], "--defend-all") || !strcmp(argv[i], "--camera") ||
            !strcmp(argv[i], "--stun") || !strcmp(argv[i], "--throw") || !strcmp(argv[i], "--bounce")) {
            // (the hit check parses its own options; the game data's are taken out first)
            char **rest = calloc((size_t)argc + 1, sizeof *rest);
            int nr = 0;
            for (int j = 0; j < argc; j++) {
                if (j > 0 && gamedata_arg(&gp, argc, argv, &j)) continue;
                rest[nr++] = argv[j];
            }
            int rc = !strcmp(argv[i], "--camera") ? xgamesim_cam_main(nr, rest, &gp)
                     : !strcmp(argv[i], "--stun") ? xgamesim_stun_main(nr, rest, &gp)
                     : !strcmp(argv[i], "--throw") ? xgamesim_throw_main(nr, rest, &gp)
                     : !strcmp(argv[i], "--bounce") ? xgamesim_bounce_main(nr, rest, &gp)
                                                  : xgamesim_hits_main(nr, rest, &gp);
            free(rest);
            return rc;
        }
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        if (harness_arg(&ho, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--stage") && i + 1 < argc) {
            // (or the stage select's key, as stage_select.toml and the standing check's reports write it)
            if (!parse_stage(&o, argv[++i]) && !(stand_key(argv[i], &o.stage_game, &o.stage_idx) && (o.stage = strchr(argv[i], ':') + 1))) {
                fprintf(stderr, "xgamesim: bad --stage %s (GAME:NAME)\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--trump") && i + 1 < argc) o.trump_rule = !strcmp(argv[++i], "exclusive") ? SM_XG_TRUMP_EXCLUSIVE : SM_XG_TRUMP_RELEASE;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) o.size_rule = !strcmp(argv[++i], "normalised") ? SM_XG_SIZE_NORMALISED : SM_XG_SIZE_HOME;
        else if (!strcmp(argv[i], "--p") && i + 1 < argc) {
            if (!parse_p(&o, argv[++i])) {
                fprintf(stderr, "xgamesim: bad --p %s (GAME:NAME, GAME one of ssb64 melee brawl sm4sh ultimate)\n", argv[i]);
                return 2;
            }
        } else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) o.ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) o.seed = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--inputs") && i + 1 < argc) {
            o.random = !strcmp(argv[++i], "random");
            o.ledge = !strcmp(argv[i], "ledge");
            o.grab = !strcmp(argv[i], "grab");
            o.proj = !strcmp(argv[i], "proj");
            o.trade = !strcmp(argv[i], "trade");
            o.ride = !strcmp(argv[i], "ride");
            o.ledgefight = !strcmp(argv[i], "ledgefight");
            o.grab |= o.trade;
        }
        else if (!strcmp(argv[i], "--grab-priority") && i + 1 < argc) {
            const char *g = argv[++i];
            o.grab_rule = !strcmp(g, "grab") ? SM_XG_GRAB_WINS : !strcmp(g, "hit") ? SM_XG_GRAB_HIT_WINS : !strcmp(g, "both") ? SM_XG_GRAB_BOTH
                                                                                                         : SM_XG_GRAB_GRABBER;
        }
        else if (!strcmp(argv[i], "--fuzz") && i + 1 < argc) fuzz = (u32)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--symmetry")) symmetry = true;
        else if (!strcmp(argv[i], "--kb-check")) o.kb_check = true;
        else if (!strcmp(argv[i], "--hitlag") && i + 1 < argc) o.hitlag_rule = !strcmp(argv[++i], "longer") ? SM_XG_HITLAG_LONGER : SM_XG_HITLAG_VICTIM;
        else if (!strcmp(argv[i], "--trace-out") && i + 1 < argc) o.trace_out = argv[++i];
        else if (!strcmp(argv[i], "--stocks") && i + 1 < argc) o.stocks = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dump-stage")) dump_stage = true;
        else if (!strcmp(argv[i], "--stand")) stand = true;
        else if (!strcmp(argv[i], "--stand-list") && i + 1 < argc) stand = true, stand_list = argv[++i];
        else if (!strcmp(argv[i], "--stand-known") && i + 1 < argc) {
            if (!stand_load_known(argv[++i])) {
                fprintf(stderr, "xgamesim: can't read %s\n", argv[i]);
                return 2;
            }
        }
        else {
            fprintf(stderr, "usage: xgamesim " GAMEDATA_USAGE " [--stage NAME] [--p GAME:FIGHTER]... [--ticks N] [--seed S] "
                            "[--inputs script|random|ledge|grab|proj|ride] [--fuzz N] [--symmetry] [--kb-check] [--hitlag victim|longer] "
                            "[--grab-priority grabber|grab|hit|both] "
                            "[--trace-out FILE] [--stocks N] [--stand | --stand-list STAGE_SELECT_TOML] [--stand-known FILE] " HARNESS_USAGE "\n");
            return 2;
        }
    }
    if (!stand && o.np > MAXP) {
        fprintf(stderr, "xgamesim: at most %d --p in a match\n", MAXP);
        return 2;
    }
    if (stand) {
        // the fighters: Mario of every game, or the --p of a game instead
        static const char *const kMario[SM_GAME_COUNT] = { NULL, "ssb64:mario", "melee:mario", "brawl:mario", "sm4sh:mario", "ultimate:mario" };
        StandFighter fs[SM_GAME_COUNT];
        s32 nf = 0;
        for (s32 g = 1; g < SM_GAME_COUNT; g++) {
            Opts q;
            memset(&q, 0, sizeof q);
            const char *name = kMario[g];
            for (s32 p = 0; p < o.np; p++)
                if (o.game[p] == g) name = o.name[p];
            if (!parse_p(&q, name)) {
                fprintf(stderr, "xgamesim: no fighter %s\n", name);
                return 2;
            }
            fs[nf++] = (StandFighter){ q.game[0], q.kind[0], "" };
            snprintf(fs[nf - 1].name, sizeof fs[nf - 1].name, "%s", name);
        }
        u32 all = 0;
        for (s32 g = 1; g < SM_GAME_COUNT; g++) all |= 1u << mgame_of(g);
        if ((gamedata_open(&gp, all) & all) != all) {
            fprintf(stderr, "xgamesim: SKIP (the standing check needs every game's data)\n");
            return 77;
        }
        int bad = 0, nbad = 0, stages = 0;
        if (!stand_list) {
            char label[64];
            snprintf(label, sizeof label, "%s:%s", kStandGame[o.stage_game], o.stage);
            int b = stand_stage(o.stage_game, o.stage_idx, label, fs, nf, &nbad);
            bad += b > 0 ? b : 0;
            stages++;
        } else {
            StageList sl;
            char err[256];
            if (stagelist_load(&sl, stand_list, err, sizeof err)) {
                fprintf(stderr, "xgamesim: %s: %s\n", stand_list, err);
                return 2;
            }
            for (s32 i = 0; i < sl.n; i++)
                for (s32 j = 0; j < sl.s[i].nkeys; j++) {
                    s32 g = 0, idx = -1;
                    if (!stand_key(sl.s[i].keys[j], &g, &idx)) {
                        printf("stand: %s: not a stage this build plays (left out)\n", sl.s[i].keys[j]);
                        continue;
                    }
                    int b = stand_stage(g, idx, sl.s[i].keys[j], fs, nf, &nbad);
                    bad += b > 0 ? b : 0;
                    stages++;
                    fflush(stdout);
                }
        }
        printf("stand: %d stages: %d failures across games, %d samples where the native fighter didn't stand\n", stages, bad, nbad);
        return bad ? 1 : 0;
    }
    if (!o.np) {
        parse_p(&o, "melee:fox");
        parse_p(&o, "brawl:metaknight");
    }
    u32 want = 1u << mgame_of(o.stage_game);
    for (s32 p = 0; p < o.np; p++) want |= 1u << mgame_of(o.game[p]);
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "xgamesim: SKIP (the match's games' data is needed)\n");
        return 0;
    }
    o.tiebreak = ho.tiebreak, o.tiebreak_seed = ho.tiebreak_seed;
    if (!build_assets(&o)) return 1;
    if (dump_stage) {
        // --dump-stage: the stage's lines as each game of the match sees them (its view, its units)
        static const char *const kKind[] = { "floor", "ceil", "rwall", "lwall" };
        for (s32 g = 1; g < SM_GAME_COUNT; g++) {
            if (!s_assets->games[g]) continue;
            const Stage *st = g == s_assets->stage_game ? &s_assets->stage : s_assets->view[g][o.size_rule].built ? &s_assets->view[g][o.size_rule].stage : NULL;
            if (!st) continue;
            printf("game %d: %d lines, blast l%.1f r%.1f t%.1f b%.1f\n", (int)g, (int)st->nlines, st->blast.left, st->blast.right, st->blast.top, st->blast.bottom);
            for (s32 l = 0; l < stage_nlines_own(st); l++) {
                const StageLine *L = &st->lines[l];
                Vec2 a = st->verts[L->v0].pos, b = st->verts[L->v0 + L->nverts - 1].pos;
                printf("  %3d %-5s (%.1f, %.1f) - (%.1f, %.1f) prev %d next %d flags %x\n", (int)l, kKind[L->kind], a.x, a.y, b.x, b.y, (int)L->prev,
                       (int)L->next, st->verts[L->v0].flags);
                // the whole polyline (SSB64 lines have more than two vertices), base positions plus the object's offset at
                // match start, with each vertex's surface flags (SM_SURF_*: 1 pass, 2 ledge left, 4 ledge right), material
                // and the game's own flags (SSB64: 0x4000 pass, 0x8000 cliff)
                Vec2 off = L->object >= 0 && L->object < st->nobjects ? st->objects[L->object].offset : (Vec2){ 0, 0 };
                printf("      obj %d verts", (int)L->object);
                for (s32 v = 0; v < L->nverts; v++) {
                    const StageVertex *V = &st->verts[L->v0 + v];
                    printf(" (%.3f, %.3f f%x m%u g%x)", V->pos.x + off.x, V->pos.y + off.y, V->flags, V->material, V->game_flags);
                }
                printf("\n");
            }
            static const char *const kPoint[] = { "spawn", "respawn", "item", "other" };
            for (s32 p = 0; p < st->npoints; p++) {
                const StagePoint *P = &st->points[p];
                printf("  point %-7s %d (%.3f, %.3f, %.3f) game_kind %d\n", P->kind >= 0 && P->kind < 4 ? kPoint[P->kind] : "?",
                       (int)P->index, P->pos.x, P->pos.y, P->pos.z, (int)P->game_kind);
            }
            printf("  camera l%.1f r%.1f t%.1f b%.1f; bounds l%.1f r%.1f t%.1f b%.1f\n", st->camera.left, st->camera.right, st->camera.top,
                   st->camera.bottom, st->bounds.left, st->bounds.right, st->bounds.top, st->bounds.bottom);
        }
        return 0;
    }
    int rc = 0;
    Run r;
    if (fuzz) {
        long hits = 0, xhits = 0, kos = 0, fails = 0, trumps = 0, grabs = 0, throws = 0, pummels = 0, hold_max = 0;
        long whiffs = 0, deferred = 0, trades = 0;
        long ph = 0, ps = 0, pr = 0, pc = 0;
        long plat[MAXP] = { 0 }, jumps[MAXP] = { 0 }, drops[MAXP] = { 0 }, lands[MAXP] = { 0 }, catches[MAXP] = { 0 }, ledge[MAXP] = { 0 };
        long side[MAXP][2] = { { 0 } }, near[MAXP][2] = { { 0 } };
        for (u32 k = 0; k < fuzz; k++) {
            checked_pass(&o, o.seed + k, false, false, &r, NULL);
            hits += r.hits, xhits += r.xhits, kos += r.kos, fails += r.fails, trumps += r.trumps;
            grabs += r.grabs, throws += r.throws, pummels += r.pummels;
            whiffs += r.whiffs, deferred += r.deferred, trades += r.trade_ticks;
            if (r.hold_max > hold_max) hold_max = r.hold_max;
            ph += r.proj_hits, ps += r.proj_shields, pr += r.proj_reflects, pc += r.proj_clanks;
            for (s32 p = 0; p < o.np; p++) {
                plat[p] += r.plat[p], jumps[p] += r.jumps[p], drops[p] += r.drops[p], lands[p] += r.lands[p];
                catches[p] += r.catches[p], ledge[p] += r.ledge[p];
                side[p][0] += r.catch_side[p][0], side[p][1] += r.catch_side[p][1];
                near[p][0] += r.near[p][0], near[p][1] += r.near[p][1];
            }
            if (r.fails) fprintf(stderr, "xgamesim: seed %u: %d failures\n", o.seed + k, r.fails);
        }
        printf("fuzz: %u matches x %ld ticks: %ld hits (%ld across games), %ld KOs, %ld ledge trumps, %ld failures\n", fuzz, o.ticks, hits,
               xhits, kos, trumps, fails);
        printf("  across games: %ld grabs, %ld throws, %ld pummels, longest hold %ld ticks; articles: %ld hits, %ld on shields, "
               "%ld reflected or absorbed, %ld clanks\n", grabs, throws, pummels, hold_max, ph, ps, pr, pc);
        printf("  grab priority: %ld grabs whiffed for a same-frame hit, %ld hits kept for the grabber, %ld ticks with both\n", whiffs,
               deferred, trades);
        for (s32 p = 0; p < o.np; p++)
            printf("  %s: %ld jumps, %ld landings, %ld ticks on a platform, %ld drops off one, %ld ledge catches (%ld ticks held; %ld left, %ld right; "
                   "%ld, %ld ticks by them)\n", o.name[p], jumps[p], lands[p], plat[p], drops[p], catches[p], ledge[p], side[p][0], side[p][1], near[p][0],
                   near[p][1]);
        return fails ? 1 : 0;
    }
    FILE *out = o.trace_out ? fopen(o.trace_out, "w") : NULL;
    // 1. the harness run: the rollback / snapshot checks it was asked for
    if (ho.fuzz_n || ho.snapshot_test || ho.snap_out || ho.snap_in) {
        FILE *h = fopen("/dev/null", "w");
        rc |= run_match(&o, &ho, o.seed, false, false, out ? out : h, &r);
        fclose(h);
        printf("harness: %s\n", rc ? "FAIL" : "ok");
        if (out) fclose(out);
        return rc;
    }
    // 2. the checked pass
    checked_pass(&o, o.seed, false, false, &r, out);
    for (s32 p = 0; p < o.np; p++)
        printf("  %s: %ld jumps, %ld landings, %ld ticks on a platform, %ld drops off one, %ld ledge catches (%ld ticks held; %ld left, %ld right; "
               "%ld, %ld ticks by them)\n", o.name[p], r.jumps[p], r.lands[p], r.plat[p], r.drops[p], r.catches[p], r.ledge[p], r.catch_side[p][0],
               r.catch_side[p][1], r.near[p][0], r.near[p][1]);
    for (s32 p = 0; p < o.np; p++) {
        printf("  ride %s: %ld ticks grounded, %ld on a line not there, %ld off its floor (worst %.3g), %ld idle ticks carried "
               "(%ld off by > 0.05, worst %.3g); %ld KOs", o.name[p], r.g_ticks[p], r.g_absent[p], r.g_off[p], (double)r.g_off_max[p],
               r.c_ticks[p], r.c_bad[p], (double)r.c_max[p], r.ko_n[p]);
        for (s32 k = 0; k < r.ko_n[p] && k < 4; k++) printf("%s%ld", k ? "," : " at ", r.ko_tick[p][k]);
        printf("; ledge held %ld ticks (%ld slid > 0.05, worst %.3g); %ld through a moving floor\n", r.l_ticks[p], r.l_bad[p],
               (double)r.l_max[p], r.tunnels[p]);
    }
    printf("match: %ld hits (%ld across games), %ld KOs, %ld ledge trumps across games; knockback checks %ld (%ld off, worst rel %.3g); %d failures\n",
           r.hits, r.xhits, r.kos, r.trumps, r.kb_checked, r.kb_bad, (double)r.kb_worst, r.fails);
    printf("hitlag pairing (cross-game launches): %ld equal, %ld differ (the victim game's own asymmetries: electric, crouch)\n",
           r.lag_same, r.lag_diff);
    printf("across games: %ld grabs, %ld throws, %ld pummels, longest hold %ld ticks; articles: %ld hits, %ld on shields, "
           "%ld reflected or absorbed, %ld clanks\n", r.grabs, r.throws, r.pummels, r.hold_max, r.proj_hits, r.proj_shields,
           r.proj_reflects, r.proj_clanks);
    if (out) fclose(out);
    rc |= r.fails != 0;
    if (symmetry) {
        // 3. the mirror: ports swapped, sticks mirrored; compare every tick
        static Sim a, b;
        (void)a, (void)b;
        Run ra, rb;
        FILE *fa = tmpfile(), *fb = tmpfile();
        checked_pass(&o, o.seed, false, false, &ra, fa);
        checked_pass(&o, o.seed, true, true, &rb, fb);
        rewind(fa);
        rewind(fb);
        char la[8192], lb[8192];
        long t = 0, bad = 0;
        f32 worst = 0.0F;
        while (fgets(la, sizeof la, fa) && fgets(lb, sizeof lb, fb)) {
            // up to the first KO: revival points are per port (each game's own), not mirror images
            if (strstr(la, "\"stocks\":3") || strstr(lb, "\"stocks\":3")) break;
            // parse the two fighters' x, y, percent, state of each line
            f32 ax[2], ay[2], ap[2], bx[2], by[2], bp[2];
            s32 as[2], bs[2];
            const char *p = la, *q = lb;
            for (int k = 0; k < 2; k++) {
                p = strstr(p, "\"state\":");
                q = strstr(q, "\"state\":");
                if (!p || !q) break;
                sscanf(p, "\"state\":%d,\"pos\":[%f,%f],\"facing\":%*d,\"percent\":%f", &as[k], &ax[k], &ay[k], &ap[k]);
                sscanf(q, "\"state\":%d,\"pos\":[%f,%f],\"facing\":%*d,\"percent\":%f", &bs[k], &bx[k], &by[k], &bp[k]);
                p++, q++;
            }
            // entity k of the first run is entity 1-k of the mirror run
            for (int k = 0; k < 2; k++) {
                f32 dx = ax[k] + bx[1 - k], dy = ay[k] - by[1 - k], dp = ap[k] - bp[1 - k];
                f32 e = sm_absf(dx) + sm_absf(dy) + sm_absf(dp);
                if (e > worst) worst = e;
                if (as[k] != bs[1 - k] || e > 0.01F) {
                    if (bad++ < 5) fprintf(stderr, "symmetry: tick %ld fighter %d: state %d/%d x %g/%g y %g/%g %% %g/%g\n", t, k, as[k],
                                           bs[1 - k], ax[k], -bx[1 - k], ay[k], by[1 - k], ap[k], bp[1 - k]);
                }
            }
            t++;
        }
        printf("symmetry: %ld ticks, %ld differing, worst %.3g\n", t, bad, (double)worst);
        rc |= bad != 0;
    }
    return rc;
}
