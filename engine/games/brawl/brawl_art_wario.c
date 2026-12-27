// brawl_art_wario.c — Wario's bike (wnWarioBike, weapon kind 96; ft_wario.rel's wnWarioBikeStatusUniqProcess*), on the article framework
// of brawl_article.c. Wario Bike (SpecialS) makes it under him (article 0, the data header's word 35). The bike's statuses are the
// article's actions: 0 Start, 2 Drive, 3 Wheelie, 5 / 6 / 7 TurnStart / TurnLoop / TurnEnd, 8 TurnDown, 9 Escape (Wario jumped off), 10 Down,
// 11, 13 Item (the bike becomes an item), read with tools/brawl_lift.py (docs/porting/brawl.md step 4) and the probe (tests/brawl/sp_wario_bike_*).
// The constants are the article struct's block (BrawlArticleDef.blk, read by byte offset as the game's wnWarioBikeParamAccesser holds them:
// the first word, 2.2, is the start speed). The rider (Wario) follows the bike: its position is written to him at the end of the bike's update
// (the game gives the bike's task the higher priority while it is ridden: the probe's rider and bike positions agree on every tick).
//
// What is not here (divergences brawl.wario.bike-*): the wheelie (stick up: the bike's pitch and the lift of its rear wheel), landing on a
// pitched bike (the rebound), the wheel-contact flicker that makes the bike's animation rate jump between two values, TurnDown (the bike falls over
// on a random turn, the roll is made), Bump, Down, Appeal, and the dropped bike as an item.
#include "brawl_article_int.h"

#include <stdio.h>
#include <string.h>

#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_env.h"

enum {
    BS_START = 0, BS_DRIVE = 2, BS_WHEELIE = 3, BS_TURN_START = 5, BS_TURN_LOOP = 6, BS_TURN_END = 7, BS_TURN_DOWN = 8, BS_ESCAPE = 9,
    BS_DOWN = 10, BS_BUMP = 11, BS_ITEM = 13,
};
// the block's byte offsets (floats unless noted)
enum {
    P_START_SPEED = 0x00, P_START_AIR_X = 0x04, P_START_AIR_Y = 0x08, P_MAX_SPEED = 0x0c, P_DECEL = 0x10, P_MIN_SPEED = 0x14, P_IDLE_SPEED = 0x18,
    P_AIR_DECEL = 0x1c, P_RATE_LO = 0x20, P_GRAVITY = 0x24, P_ATK_POWER = 0x30, P_ATK_SPEED = 0x34, P_RATE_MAX = 0x40, P_RATE_MIN = 0x44,
    P_PITCH_STICK = 0x4c, P_ACCEL = 0x54, P_PITCH_MAX = 0x5c, P_PITCH_UP = 0x60, P_PITCH_REST = 0x64, P_WHEELIE_FRAMES = 0x70, P_TURN_BRAKE = 0x78, P_TURN_ROLL = 0x7c, P_TURN_LIMIT = 0x80,
};
// ra_bit numbers of the bike (RA-Bit n) that the lifted code uses, and ours
enum { RB_EVENT_START = 0, RB_ATK_OFF = 10, RB_TURN_FALL = 9, RB_TURN_ZERO = 3, RB_FIRST = 13, RB_AIR = 14 };

static f32 pf(const BrawlArticleDef *d, u32 off)
{
    f32 v = 0.0F;
    if (d && off / 4 < d->nblk) memcpy(&v, &d->blk[off / 4], 4);
    return v;
}
static f32 P(const World *w, const Entity *a, u32 off) { return pf(brawl_art_def(w, a), off); }
static s32 PI(const World *w, const Entity *a, u32 off)
{
    const BrawlArticleDef *d = brawl_art_def(w, a);
    return d && off / 4 < d->nblk ? (s32)d->blk[off / 4] : 0;
}

static bool rb(const BrawlArtExt *x, int n) { return (x->ra_bit >> n) & 1; }
static void rb_set(BrawlArtExt *x, int n, bool v) { x->ra_bit = v ? x->ra_bit | (1u << n) : x->ra_bit & ~(1u << n); }

static Entity *rider(World *w, Entity *a) { return article_owner(w, a); }

void brawl_wbike_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    (void)w;
    a->posture.pos = a->posture.pos_prev = owner->posture.pos;
    a->posture.facing = owner->posture.facing;
    x->ground = 0;   // (the trace: false through the Start, true from the first Drive frame)
    *motion0 = 15;
    *status0 = BS_START;
    for (int i = 0; i < 10; i++) x->ra_float[i] = 0.0F;
}

// The rider's pull-along: his position and facing are the bike's (his own fix position does the same: ftWarioStatusUniqProcessSpecialSCommon)
static void carry(World *w, Entity *a)
{
    Entity *o = rider(w, a);
    BrawlExt *xo = o ? brawl_ext(o) : NULL;
    if (!xo || xo->status < 0x124 || xo->status > 0x12D || xo->status == 0x12C) return;
    if (xo->status == 0x12B && ((xo->ra_bit[0] >> 17) & 3)) return;   // (he has left)
    o->posture.pos = a->posture.pos;
    o->posture.facing = a->posture.facing;
}

void brawl_wbike_act(World *w, Entity *a) { (void)w, (void)a; }

// --- the floor ---------------------------------------------------------------------------------------------------------------
// The floor line under the bike's position (the bike looks down from 8 above), and its height there
static s32 floor_under(World *w, Vec3 p, f32 *y)
{
    f32 dist;
    s32 line = env_floor_below(w, (Vec2){ p.x, p.y + 8.0F }, &dist);
    if (line >= 0) *y = p.y + 8.0F + dist;
    return line;
}

// Where a turning bike stops: its centre this far inside the end of its floor (the probe: -86.866 for a floor ending at -86.876)
#define EDGE_PAD 0.01F

// --- the energy step (the bike's weapon kinetic module) -------------------------------------------------------------------------
// The motion energy's speed is updated from what the last fix position left, then the bike moves by it. On the ground (Drive): accelerating by
// the stick adds up to the top speed; with none it slows by +0x10 down to +0x14 (not in the first eleven frames of the status); the first frame of a
// Drive that follows the start takes the idle speed (+0x18) whatever the start gave (the probe: 2.2 in the trace row, 1.3 moved), one that follows a turn
// the lowest speed plus its acceleration. In the air the speed slows by +0x1c and gravity (+0x24 a frame, at most +0x08) moves it down.
// ref: Down's air speed: the probe's bike (sp_wario_bike_escape) rolls off a floor's end at 1.3 (the idle speed) and 1.1 a tick later; Escape's is P_AIR_DECEL
#define DOWN_AIR_DECEL 0.2F   /* the Down bike's speed in the air falls by this a tick after the first (the probe: 1.3, 1.1) */

bool brawl_wbike_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->fresh || x->hitlag > 0) return true;   // (a hit freezes it; a bike made this frame has had its update)
    s32 st = x->status;
    bool drive = st == BS_DRIVE, turn = st == BS_TURN_START || st == BS_TURN_LOOP || st == BS_TURN_END, escape = st == BS_ESCAPE || st == BS_DOWN;
    bool wheelie = st == BS_WHEELIE;
    if (st == BS_TURN_DOWN) {   // the fallen bike slides on by the fall animation's root motion (claim brawl.wario.bike-turndown)
        static const f32 kSlide[21] = { 2.5F, 2.5F, 2.5F, 1.8742F, 1.317F, 0.8639F, 0.515F, 0.2701F, 0.1294F, 0.0776F, 0.052F, 0.0364F, 0.0307F, 0.0212F,
                                        0.004F, -0.0087F, -0.0171F, -0.021F, -0.0205F, -0.0155F, -0.0062F };
        u32 k = a->sm.frame;
        f32 d = k >= 1 && k <= 21 ? kSlide[k - 1] : 0.0F;
        x->speed[0] = d * (f32)a->posture.facing;
        a->posture.pos.x += x->speed[0];
        return true;
    }
    if (st == BS_BUMP) {   // the bumped bike is thrown back by the bump animation's root motion (the probe, sp_wario_bike_bump: 2.5 four frames, then 1.293)
        static const f32 kBump[5] = { 2.5F, 2.5F, 2.5F, 2.5F, 1.293F };
        u32 k = a->sm.frame;
        f32 d = k >= 1 && k <= 5 ? kBump[k - 1] : 0.0F;
        x->speed[0] = -d * (f32)a->posture.facing;
        a->posture.pos.x += x->speed[0];
        return true;
    }
    if (!drive && !turn && !escape && !wheelie) return true;
    f32 v = x->speed[0], s = v < 0.0F ? -1.0F : 1.0F;
    if (wheelie) {   // the wheelie holds the stick's acceleration off (execStatus zeroes it) and slows from its first frame, down to the lowest speed
        f32 lo = P(w, a, P_MIN_SPEED), dec = P(w, a, P_DECEL);
        x->ground = 0;
        if (sm_absf(v) > lo) {
            v -= s * dec;
            if (sm_absf(v) < lo) v = s * lo;
        }
    } else if (drive) {
        x->ground = !rb(x, RB_AIR);
        if (rb(x, RB_FIRST)) {
            rb_set(x, RB_FIRST, false);
            if (x->prev_status == BS_TURN_END && !rb(x, RB_AIR)) {   // a Drive out of the turn: the lowest speed, then the acceleration
                v = P(w, a, P_MIN_SPEED) * (f32)a->posture.facing;
                s = v < 0.0F ? -1.0F : 1.0F;
                v += x->accel[0];
            } else {
                v = s * P(w, a, P_IDLE_SPEED);
            }
        } else if (rb(x, RB_AIR)) {
            if (a->sm.frame >= 11) v -= s * P(w, a, P_AIR_DECEL);   // (held as on the ground for the first eleven frames)
        } else {
            // from the eleventh frame of Drive the speed slows by +0x10 (down to +0x14) before the acceleration is added (the probe: 1.9 -> 2.035
            // with the stick held); the top speed clamps it
            f32 lo = P(w, a, P_MIN_SPEED), dec = P(w, a, P_DECEL);
            if (a->sm.frame >= 11 && sm_absf(v) > lo) {
                v -= s * dec;
                if (sm_absf(v) < lo) v = s * lo;
            }
            if (x->accel[0] != 0.0F) {
                v += x->accel[0];
                f32 top = P(w, a, P_MAX_SPEED);
                if (sm_absf(v) > top) v = (v < 0.0F ? -top : top);
            }
        }
    } else if (turn) {   // the turn's brake (+0x78 a frame) to rest
        f32 b = P(w, a, P_TURN_BRAKE);
        if (sm_absf(v) <= b) v = 0.0F;
        else v -= s * b;
    } else {             // Escape: the Drive's slow-down (no wait); in the air as there
        if (rb(x, RB_AIR)) {
            if (rb(x, RB_FIRST)) {
                rb_set(x, RB_FIRST, false);
                v = s * P(w, a, P_IDLE_SPEED);
            } else {
                v -= s * (st == BS_DOWN ? DOWN_AIR_DECEL : P(w, a, P_AIR_DECEL));
            }
        } else {
            // (Down slows the same way but to a stop, not to the lowest speed: the probe's 1.3 falls by 0.015 a tick to 0)
            f32 lo = st == BS_DOWN ? 0.0F : P(w, a, P_IDLE_SPEED), dec = P(w, a, P_DECEL);
            if (st == BS_DOWN) v = sm_absf(v) <= dec ? 0.0F : v - s * dec;
            else if (sm_absf(v) > lo) {
                v -= s * dec;
                if (sm_absf(v) < lo) v = s * lo;
            }
        }
    }
    x->speed[0] = v;
    f32 nx = a->posture.pos.x + v, ny = a->posture.pos.y;
    if (rb(x, RB_AIR)) {
        // gravity first, then the move; a floor under the fall lands the bike (the pitched landing's rebound is not made)
        f32 g = P(w, a, P_GRAVITY), lim = P(w, a, P_START_AIR_Y);
        x->gy[0] -= g;
        if (x->gy[0] < -lim) x->gy[0] = -lim;
        ny += x->gy[0];
        f32 fy;
        s32 line = floor_under(w, v3(nx, a->posture.pos.y, 0.0F), &fy);
        if (line >= 0 && x->gy[0] <= 0.0F && ny <= fy + 0.01F && a->posture.pos.y >= fy - 0.5F) {
            ny = fy + 0.01F;
            rb_set(x, RB_AIR, false);
            x->gy[0] = 0.0F;
            x->ground = 1;
        }
    } else {
        f32 fy;
        s32 line = floor_under(w, v3(nx, ny, 0.0F), &fy);
        if (drive && line >= 0 && x->prev_status == BS_WHEELIE && a->sm.frame <= 1) ny = fy;   // (the wheelie's end: the bike drops back on the floor, the probe's first Drive tick)
        if (turn) {
            // a turning bike cannot leave its floor: it stops just past the end of it (the floor is looked for behind it,
            // as the centre may already be over the edge)
            if (line < 0) {
                f32 cur;
                s32 l0 = floor_under(w, v3(a->posture.pos.x - s * 1.5F, a->posture.pos.y, 0.0F), &cur);
                Vec2 e0, e1;
                if (l0 >= 0 && env_line_end(w, l0, false, &e0) && env_line_end(w, l0, true, &e1)) {
                    f32 lo = e0.x < e1.x ? e0.x : e1.x, hi = e0.x < e1.x ? e1.x : e0.x;
                    nx = s < 0.0F ? lo + EDGE_PAD : hi - EDGE_PAD;
                }
            }
        } else if (wheelie) {
            // (the wheelie's place comes from its rear wheel, wheelie_step)
        } else if (line < 0) {   // off the end of the floor: airborne, the speed the idle one on the next frame
            rb_set(x, RB_AIR, true);
            rb_set(x, RB_FIRST, true);
            x->gy[0] = 0.0F;
            ny += 0.01F;
            x->ground = 0;
        }
    }
    a->posture.pos.x = nx;
    a->posture.pos.y = ny;
    return true;
}

void brawl_wbike_stage(World *w, Entity *a) { (void)w, (void)a; }

// --- Drive ---------------------------------------------------------------------------------------------------------------------

// Drive's execFixPos (0x8108F118): the acceleration from the stick, the pitch, the turn
static void drive_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *o = rider(w, a);
    if (!o) return;
    const BrawlExt *xo = brawl_cext(o);
    f32 sx = xo->pad.stick[0];
    f32 lr = (f32)a->posture.facing;
    bool air = rb(x, RB_AIR);
    f32 acc = 0.0F;
    if ((sx < 0.0F ? -1.0F : 1.0F) == lr) acc = P(w, a, P_ACCEL) * sx;
    x->accel[0] = air ? 0.0F : acc;
    x->accel[1] = 0.0F;
    // ref: Drive::execFixPos (0x8108f118): on the floor with the rear wheel down, the stick up lifts the front by +0x60 a frame times the stick (at most
    // +0x5c), and above the resting rate +0x64 that is a wheelie (status 3, changeStatusRequest 3) instead of the acceleration and the turn
    f32 sy = x->ra_float[10], up = 0.0F;   // (the stick up as it was two ticks ago: the probe starts the wheelie on the second tick after the push)
    if (!air && sy > 0.0F) {
        up = P(w, a, P_PITCH_UP) * sy;
        if (up > P(w, a, P_PITCH_MAX)) up = P(w, a, P_PITCH_MAX);
    }
    bool wheel = up > P(w, a, P_PITCH_REST);
    if (wheel) {
        brawl_art_change_status(w, a, BS_WHEELIE);
        x->ra_float[0] += up;
        x->accel[0] = 0.0F;
        x->ra_int[2] = 0;
    }
    // the pitch (RA-Float 0): in the air the stick turns the bike (+0x4c a frame times its length) within +-45 degrees; on the flat floor it
    // settles at 0 by +0x64
    f32 t5 = x->ra_float[0], f30 = t5;
    if (air && !x->fresh) {
        f32 k = P(w, a, P_PITCH_STICK) * sm_absf(sx);
        if ((sx < 0.0F ? -1.0F : 1.0F) == lr) {
            f30 = t5 - k;
            if (f30 < -45.0F) f30 = -45.0F;
        } else if (sm_absf(sx) > 0.0F) {
            f30 = t5 + k;
            if (f30 > 45.0F) f30 = 45.0F;
        }
    } else {
        f32 r = P(w, a, P_PITCH_REST);
        f30 = t5 > 0.0F ? (t5 - r < 0.0F ? 0.0F : t5 - r) : t5 < 0.0F ? (t5 + r > 0.0F ? 0.0F : t5 + r) : 0.0F;
    }
    if (!wheel) {
        x->ra_float[0] = f30;
        x->ra_float[8] = -f30;   // (the bike's rotation about x as the rider reads it: Posture.setRot(-pitch))
    }
    // a push against the way it faces turns it round (on the ground)
    if (!wheel && !air && sm_absf(sx) > 0.0F && (sx < 0.0F ? -1.0F : 1.0F) != lr) {
        brawl_art_change_status(w, a, BS_TURN_START);
        {   // the turn-in plays at a rate from the speed it starts at: +0x44 at +0x20, +0x40 from the idle speed (five frames at the top)
            f32 q = (sm_absf(x->speed[0]) - P(w, a, P_RATE_LO)) / (P(w, a, P_IDLE_SPEED) - P(w, a, P_RATE_LO));
            q = q < 0.0F ? 0.0F : q > 1.0F ? 1.0F : q;
            x->rate = P(w, a, P_RATE_MIN) + q * (P(w, a, P_RATE_MAX) - P(w, a, P_RATE_MIN));
        }
        return;
    }
    // Motion.setRate: between +0x44 and +0x40 by the speed's place between the low and the top speed
    f32 spd = sm_absf(x->speed[0]);
    bool wheels = !air;
    f32 f1 = spd - (wheels ? P(w, a, P_MIN_SPEED) : P(w, a, P_RATE_LO));
    f32 f2 = wheels ? P(w, a, P_MAX_SPEED) - P(w, a, P_MIN_SPEED) : P(w, a, P_IDLE_SPEED) - P(w, a, P_RATE_LO);
    if (f1 < 0.0F) f1 = 0.0F;
    else if (f1 > f2) f1 = f2;
    x->rate = P(w, a, P_RATE_MIN) + f1 / f2 * (P(w, a, P_RATE_MAX) - P(w, a, P_RATE_MIN));
}

// Drive's execFixPosCounter (0x8108EF30): the bike's attack grows with its speed. At or under +0x34 (0.8) the attack is off (saved here, RA-Bit 10);
// above it, the attack's power is +0x30 (1.5) times the speed's place between +0x34 and the top speed
static void drive_counter(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 spd = sm_sqrtf(x->speed[0] * x->speed[0] + x->gy[0] * x->gy[0]), lo = P(w, a, P_ATK_SPEED), top = P(w, a, P_MAX_SPEED);   // (m110:1526c: the length)
    if (spd <= lo) {
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            if (a->hit.hb[i].state == SM_HB_OFF) continue;
            x->wb_hb = a->hit.hb[i];
            x->wb_hb_on = 1;
            a->hit.hb[i].state = SM_HB_OFF;
            rb_set(x, RB_ATK_OFF, true);
        }
        return;
    }
    if (rb(x, RB_ATK_OFF) && x->wb_hb_on) {
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (a->hit.hb[i].state == SM_HB_OFF) {
                a->hit.hb[i] = x->wb_hb;
                a->hit.hb[i].state = SM_HB_NEW;
                break;
            }
        x->wb_hb_on = 0;
        rb_set(x, RB_ATK_OFF, false);
    }
    x->atk_mul = P(w, a, P_ATK_POWER) * ((spd - lo) / (top - lo));
}

// Utility's execFixPosCounter (0x8108E0E8), the smoke part: the bike's follow effect (ef_wario 11 run smoke while the stick pushes it on, 14 when it
// does not, 14 in the air) is replaced when the situation changes, and while the wheels are on the floor dust puffs come every 11 (fast) or 6
// (middling) frames. RA-Basic 4/5/6 are the puff counter and the current effect (our RA int 4, 6; 0 = none). The wheel bits 4-6 are all "not RB_AIR".
// Cosmetic: the sim never reads it back (claim brawl.wario.bike-smoke).
static void bike_follow(World *w, Entity *a, u32 gid)
{
    BrawlArtExt *x = brawl_art(a);
    f32 zf[16] = { 0 };
    s32 iv[16] = { 0 };
    if (x->ra_int[6] > 0) {
        iv[0] = x->ra_int[6];
        brawl_gfx_event(w, a, 0x11150000u, zf, iv, 2);
        iv[0] = 0;
    }
    brawl_art_effect(w, a, (22u << 16) | gid, 16, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, false);
    x->ra_int[6] = (s32)((22u << 16) | gid);
}

static void bike_smoke(World *w, Entity *a, f32 spd, f32 stick_x)
{
    BrawlArtExt *x = brawl_art(a);
    bool ground = !rb(x, RB_AIR);
    u32 cur = x->ra_int[6] > 0 ? (u32)x->ra_int[6] & 0xFFFFu : 0;
    if (!ground) {
        if (x->ra_int[6] <= 0) bike_follow(w, a, 14);
    } else if (spd == 0.0F) {
        // (at rest the game keeps the effect it has and starts none)
    } else if (sm_absf(stick_x) <= 0.5F) {
        if (cur != 14) bike_follow(w, a, 14);
    } else if ((stick_x < 0.0F ? -1.0F : 1.0F) == (f32)a->posture.facing) {
        if (cur != 11) bike_follow(w, a, 11);
    }
    // (RA-Bit 5, the front wheel on the floor, comes from a ray per wheel that is not made; it is taken as set from the tenth frame of the status:
    // the dust of a ride starts that late in the probe. Divergence brawl.wario.bike-dust-cadence)
    if (ground && a->sm.frame >= 10) {
        f32 top = P(w, a, P_MAX_SPEED);
        x->ra_int[4]++;
        if (spd > 0.7F * top) {
            if (x->ra_int[4] > 10) {
                brawl_art_effect(w, a, 10u, 0, v3(-20.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
                x->ra_int[4] = 0;
            }
        } else if (spd > 0.3F * top) {
            if (x->ra_int[4] > 5) {
                brawl_art_effect(w, a, 28u, 0, v3(-10.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
                x->ra_int[4] = 0;
            }
        }
    }
}

static void bike_smoke_tick(World *w, Entity *a)
{
    const BrawlArtExt *x = brawl_art(a);
    const Entity *o = rider(w, a);
    f32 spd = sm_sqrtf(x->speed[0] * x->speed[0] + x->gy[0] * x->gy[0]);
    bike_smoke(w, a, spd, o ? brawl_cext(o)->pad.stick[0] : 0.0F);
}

// ref: wnWarioBikeStatusUniqProcessEscape::execFixPos (m110:19220, 0x8109116c), with the map correction's wheel bits (Utility::execMapCorrection,
// m110:158d8: RA-Bit 4 / 5 / 6, one ray per wheel and the body): with every wheel off the floor the riderless bike becomes the item at once
// (changeStatusRequest 13, Item). The rays are not made here: the bike's centre may be past the end of the floor with its rear wheel still on it,
// which is 9 behind the centre (probe, reset_wario_bike: the bike rolls off the end -86.876 and is the item when its centre is -96.57, not at -95.32).
// Not made: the slow-down to status 11 (Bump, the parameter at +0x8c reads 0 here), Down (the rider's launch, event 1111 / 2111). Without the Item
// the bike stayed in Escape for good, so Wario never made another (bike_of). Claim brawl.wario.bike-wheel, divergence brawl.wario.bike-left
static void escape_end(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (!rb(x, RB_AIR)) return;
    f32 fy;
    f32 rear = a->posture.pos.x - (f32)a->posture.facing * 9.0F;
    bool rear_on = floor_under(w, v3(rear, a->posture.pos.y, 0.0F), &fy) >= 0 && sm_absf(fy - a->posture.pos.y) < 1.0F;
    if (!rear_on) brawl_art_change_status(w, a, BS_ITEM);
}

// Down (the rider's launch, brawl.wario.bike-escape): the bike rolls on as in Escape; the probe's (sp_wario_bike_escape) went off the end of Final Destination
// at tick 304 (the centre 1.3 past the floor's end, the rear wheel still 9 over it) and was the item two ticks later, so it is not Escape's wheel rule: the
// status's own transition (not read) is a count of the ticks since it left the floor. Counted in ra_int[8] (ra_int[4] is the dust's).
static void down_end(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (!rb(x, RB_AIR)) {
        x->ra_int[8] = 0;
        if (x->speed[0] == 0.0F) brawl_art_change_status(w, a, BS_BUMP);   // rolled to a stop: it bumps (and falls over; the motion's end is the item)
        return;
    }
    if (++x->ra_int[8] >= 3) brawl_art_change_status(w, a, BS_ITEM);
}

#define WITEM_DRAG 0.0025F
#define WITEM_GRAVITY 0.088F
#define WITEM_FALL 3.0F
#define WITEM_REST 3.95F   /* the item's origin over the floor it rests on (the probe: 4.6 over a floor at 0.65) */

// ref: BaseItem::processGameProc (0x80994D70): past the dead range's left, right or bottom (soGroundUtil::checkDeadArea) the item ends: state 6 on that frame,
// gone the next, as the other items do (the probe's turnip and Gyro; claim brawl.art.dead-area). It fell to y -300 before it went. Shared by the lying
// bike's fall and a thrown bike's flight (a thrown bike fell past the line for good before this check ran there).
static bool item_dead_area(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const Stage *st = world_stage(w);
    if (!st || !(a->posture.pos.x < st->blast.left || a->posture.pos.x > st->blast.right || a->posture.pos.y < st->blast.bottom)) return false;
    if (x->la_int[3] == 6) {
        brawl_sound_play(w, a, BSND_ITEM_VANISH);   // (the tick after the end began: sndModPlay 8111 of the item, probe sp_wario_bike_escape t363, as R.O.B.'s Gyro)
        brawl_art_remove(w, a);
    } else {
        x->la_int[3] = 6;
        brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);   // (ef_common[34] EraseSmoke where the end begins, as the other items')
    }
    return true;
}

// A resting bike item: it settles onto the floor (the probe's 4.73 settling to 4.6); with none under it, it falls (the bike's gravity)
static void item_step(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->la_int[3] == BRAWL_WITEM_EATEN) return;   // (Wario's mouth carries it: brawl_ft_wario.c)
    x->la_int[7]++;
    f32 fy;
    s32 line = floor_under(w, v3(a->posture.pos.x, a->posture.pos.y - WITEM_REST, 0.0F), &fy);
    f32 rest = fy + WITEM_REST;
    if (line >= 0 && a->posture.pos.y - WITEM_REST <= fy + 0.2F) {   // on the floor: it eases to its rest height
        a->posture.pos.y = rest + (a->posture.pos.y - rest) * 0.94F;
        x->ground = 1;
        x->gy[0] = 0.0F;
        x->speed[0] = 0.0F;
        x->la_int[9] = 0;
        return;
    }
    x->ground = 0;
    if (x->la_int[9]) {   // thrown off the end of a floor by the bike's speed (not the bike's own fall)
        x->speed[0] += x->speed[0] < 0.0F ? WITEM_DRAG : -WITEM_DRAG;
        x->gy[0] -= WITEM_GRAVITY;
        if (x->gy[0] < -WITEM_FALL) x->gy[0] = -WITEM_FALL;
        a->posture.pos.x += x->speed[0];
    } else {
        x->gy[0] -= P(w, a, P_GRAVITY);
        if (x->gy[0] < -P(w, a, P_START_AIR_Y)) x->gy[0] = -P(w, a, P_START_AIR_Y);
    }
    a->posture.pos.y += x->gy[0];
    if (item_dead_area(w, a)) return;
    if (line >= 0 && a->posture.pos.y < rest) {
        a->posture.pos.y = rest;
        x->gy[0] = 0.0F;
        x->speed[0] = 0.0F;
        x->la_int[9] = 0;
        x->ground = 1;
    }
}

// The dropped bike of Wario's (the item), if he has one out
Entity *brawl_wbike_item(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_WBIKE && brawl_cart(a)->la_int[6] && !brawl_cart(a)->remove && article_owner(w, a) == owner)
            return a;
    }
    return NULL;
}

// Chomp has taken the item: it goes to the mouth (state 2) and is gone with the eating (`done`)
void brawl_wbike_item_eaten(World *w, Entity *a, bool done, Vec3 mouth)
{
    BrawlArtExt *x = brawl_art(a);
    if (done) {
        brawl_art_remove(w, a);
        return;
    }
    x->la_int[3] = BRAWL_WITEM_EATEN;
    a->art.credit = (s8)article_credit(w, entity_index(w, article_owner(w, a)));   // (held, the probe lists its owner)
    x->ground = 0;
    a->posture.pos = mouth;
}

// The item's state in the trace (the probe: 4 at rest, 2 in the mouth)
bool brawl_wbike_item_row(const Entity *a, s32 *state)
{
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_WBIKE || !x->la_int[6]) return false;
    // (the probe: 3 on the tick a bike is made over a floor, then 4; dropped in the air (the wheelie's fall) 3 for its first three ticks)
    *state = x->la_int[3] == BRAWL_WITEM_REST && (x->la_int[7] < (x->la_int[8] ? 3 : 0) || (x->la_int[9] && !x->ground)) ? 3 : x->la_int[3];   // (3 while it flies off a floor's end: sp_wario_bike_escape)
    return true;
}

// --- the bike as a heavy item (claims brawl.item.heavy, brawl.item.param-block) --------------------------------------------------------------------------
// The dropped bike is itKind 92 of ItmParam.pac: size class i[1] = 1 (heavy), hold kind i[2] = 2, life f[41] = 26, throw scale f[1] = 0.6, gravity f[7] = 0.088, fall limit
// f[8] = 3.0, x friction f[34] = 0.0025, on a hit speed (-f[32] vx, f[32] vy + f[33]) = (0, 1.8), and the thrown damage of f[38] + f[39] |v| on top of the hitbox's own
// (probe sp_items_bike_throw_*: 21.84 = 1.05 x (8 - 0.4 + 3 x 4.4), the throw's unscaled speed). Any fighter takes it up (HeavyGet 251 -> Item_Lift_Wait 152 -> HeavyWalk
// 252 / 253), throws it with HeavyThrow 272..279 at the fighter's table row (brawl_item_throw_row) scaled by f[1] (x by its square, y by it); a throw backward (273, 277)
// goes the other way. States of the item row: 4 lying, 2 held, 5 thrown.
enum { WI_KIND = 92, WI_HELD = 2, WI_THROWN = 5, WI_END = 6, WI_BROKEN = 7 };

static bool wi_item(const Entity *a) { return brawl_is_article(a) && brawl_cart(a)->code == BRAWL_ARTC_WBIKE && brawl_cart(a)->la_int[6] && !brawl_cart(a)->remove; }

// A lying bike item a fighter's item-get area can meet
bool brawl_wbike_pickable(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return wi_item(a) && x->la_int[3] == BRAWL_WITEM_REST && x->ground && !x->la_int[9];
}

// The bike item a fighter holds (not the one in Wario's mouth)
static Entity *wi_held(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (wi_item(a) && brawl_cart(a)->la_int[3] == WI_HELD && brawl_cart(a)->la_int[11] && article_owner(w, a) == e) return a;
    }
    return NULL;
}

// ref: itManager / soItemManageModuleImpl::haveItem (0x807C3558): the item's kind, hold kind (i[2]) and trait word (i[3]) for the fighter's item terms
bool brawl_wbike_held(World *w, const Entity *e, s32 *kind, s32 *wait_kind, u32 *trait)
{
    if (!wi_held(w, e)) return false;
    *kind = WI_KIND;
    *wait_kind = brawl_itm_i(w, WI_KIND, BII_HOLD, 2);
    *trait = (u32)brawl_itm_i(w, WI_KIND, BII_TRAIT, 0);
    return true;
}

// 1F 00 Pickup Item (HeavyGet's fourth frame): the bike is his; its animation restarts and it rides his RHaveN
void brawl_wbike_take(World *w, Entity *e, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    article_hand_over(w, a, e);
    x->la_int[3] = WI_HELD;
    x->la_int[11] = 1;   // (carried by a fighter: the mouth's is 0)
    x->la_int[7] = 0;
    x->frame = 0.0F;
    x->ground = 0;
    x->speed[0] = x->speed[1] = x->gy[0] = 0.0F;
    hitbox_clear_all(&a->hit);
}

// The held bike on its holder's hand node (RHaveN)
static void wi_to_hand(World *w, Entity *a)
{
    Entity *o = article_owner(w, a);
    if (!o) return;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, o, m);
    s32 hn = brawl_have_node(w, o, nb);
    if (hn >= 0) a->posture.pos = v3(m[hn].m[3][0], m[hn].m[3][1], m[hn].m[3][2]);
}

// The three hitboxes of the thrown bike (the probe's: damage 7 / 8 / 9, sizes 3 / 5 / 6, angle 361, base knockback 50, no growth). Their places ride nodes of the bike's
// model, which tumbles in three dimensions and is not posed here: each sits at the place it has in the probe's first tick of a forward throw and turns about the bike's origin
// in the x-y plane (the probe's forward throw: -1.7, -3.2 and -3.6 degrees a tick), the other way for a throw backward (divergence brawl.item.bike-hitbox-pos)
static const f32 kWiDmg[3] = { 7.0F, 8.0F, 9.0F }, kWiSize[3] = { 3.0F, 5.0F, 6.0F }, kWiRate[3] = { 1.7F, 3.2F, 3.6F };
static const Vec3 kWiOff[3] = { { -0.62F, 2.14F, 2.84F }, { 5.11F, 4.83F, -0.76F }, { -6.18F, 2.88F, 9.69F } };

static void wi_hitbox_offsets(Entity *a, f32 dir, s32 t)
{
    for (u32 i = 0; i < 3; i++) {
        f32 r = sm_sqrtf(kWiOff[i].x * kWiOff[i].x + kWiOff[i].y * kWiOff[i].y);
        f32 sn, cs;
        brawl_sincos_rad(brawl_atan2_rad(kWiOff[i].y, kWiOff[i].x) - dir * 0.017453292F * kWiRate[i] * (f32)t, &sn, &cs);
        // (an article hitbox offset is (-z, y, x) of the place it ends at, x also by the facing)
        a->hit.hb[i].offset = v3(-kWiOff[i].z, r * sn, r * cs * dir);
    }
}

static void wi_hitboxes(World *w, Entity *a, f32 dir)
{
    hitbox_clear_all(&a->hit);
    for (u32 i = 0; i < 3; i++)
        brawl_art_hitbox(w, a, i, kWiDmg[i], 361, 0.0F, 50.0F, 0.0F, kWiSize[i], v3(0.0F, 0.0F, 0.0F), SM_HBF_GROUND | SM_HBF_AIR, (1u << 22) | (2u << 6) | (2u << 9), 0);
    wi_hitbox_offsets(a, dir, 0);
}

// 1F 0E Throw Item at the event's offset from the thrower: the table row of the throw motion, scaled by the item's f[1]
void brawl_wbike_throw_item(World *w, Entity *e, f32 ox, f32 oy, bool placed)
{
    Entity *a = wi_held(w, e);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    s32 mot = brawl_ext(e)->motion;
    bool back = mot == 273 || mot == 277;   // (HeavyThrowB: Reverse Direction comes after the throw event, and the bike leaves the other way)
    f32 dir = back ? -lr : lr, row[3], vx = 0.0F, vy = 0.0F, s = brawl_itm_f(w, WI_KIND, BIF_THROW_SCALE, 0.6F);
    x->la_float[0] = 0.0F;
    if (brawl_item_throw_row(w, mot, row)) {
        f32 sn, cs;
        brawl_sincos_rad(0.017453292F * row[1], &sn, &cs);
        vx = row[0] * cs * s * s;
        vy = row[0] * sn * s;
        // ref: BaseItem::throwAttack (0x80998B1C) is given the unscaled throw vector; the hit's own speed damage f[38] + f[39] |v| of that
        x->la_float[0] = brawl_itm_f(w, WI_KIND, 38, -0.4F) + brawl_itm_f(w, WI_KIND, 39, 3.0F) * row[0];
    }
    {   // Fighter::notifyThrowItem: the throw's flash and sound
        Mat43 hm[SM_MAX_BONES];
        brawl_item_throw_fx(w, e, mot, brawl_have_node(w, e, brawl_skel_pose(w, e, hm)));
        brawl_sound_play(w, e, BSND_ITEM_THROW);
    }
    a->posture.pos = a->posture.pos_prev = v3(e->posture.pos.x + lr * ox, e->posture.pos.y + oy, 0.0F);
    a->posture.facing = e->posture.facing;
    x->speed[0] = dir * vx;
    x->gy[0] = vy;
    x->la_int[3] = WI_THROWN;
    x->la_int[11] = 0;
    x->la_int[12] = 1;   // (the throw's own tick: it stays where it was put)
    x->la_int[13] = 0;
    x->la_float[1] = dir;
    x->frame = 0.0F;
    x->pow_mul = brawl_cext(e)->pow_mul;
    wi_hitboxes(w, a, dir);
    brawl_art_place_hitboxes(w, a);   // (its hitboxes stand where it is now, and came from there)
    for (u32 i = 0; i < SM_HITBOXES; i++) a->hit.hb[i].pos_prev = a->hit.hb[i].pos;
    (void)placed;
}

// A thrown bike's flight: the fall and the x friction of its parameters; a floor ends it (it lies where it landed: the settle of its landing animation is not made,
// divergence brawl.item.bike-landing); what it hits sends it up at f[33] (brawl_wbike_resolve)
static void wi_flight(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->la_int[12]) {
        x->la_int[12] = 0;
        return;
    }
    f32 drag = brawl_itm_f(w, WI_KIND, BIF_FRICTION, WITEM_DRAG), g = brawl_itm_f(w, WI_KIND, BIF_GRAVITY, WITEM_GRAVITY), fall = brawl_itm_f(w, WI_KIND, BIF_FALL, WITEM_FALL);
    if (x->speed[0] > drag) x->speed[0] -= drag;
    else if (x->speed[0] < -drag) x->speed[0] += drag;
    else x->speed[0] = 0.0F;
    x->gy[0] -= g;
    if (x->gy[0] < -fall) x->gy[0] = -fall;
    a->posture.pos_prev = a->posture.pos;
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->gy[0];
    // the hit's speed damage reads the speed it has now (the probe's second tick: 1.6230 gives 13.0928 = 1.05 x (8 - 0.4 + 3 x 1.6230)); on its throw tick, the unscaled throw's
    x->la_float[0] = brawl_itm_f(w, WI_KIND, 38, -0.4F) + brawl_itm_f(w, WI_KIND, 39, 3.0F) * sm_sqrtf(x->speed[0] * x->speed[0] + x->gy[0] * x->gy[0]);
    x->la_int[13]++;
    wi_hitbox_offsets(a, x->la_float[1], x->la_int[13]);
    brawl_art_place_hitboxes(w, a);
    if (item_dead_area(w, a)) {
        hitbox_clear_all(&a->hit);
        return;
    }
    f32 fy;
    if (x->gy[0] <= 0.0F && floor_under(w, v3(a->posture.pos.x, a->posture.pos.y - WITEM_REST, 0.0F), &fy) >= 0 && a->posture.pos.y - WITEM_REST <= fy) {
        a->posture.pos.y = fy + WITEM_REST;
        x->speed[0] = x->gy[0] = 0.0F;
        x->la_int[3] = BRAWL_WITEM_REST;
        x->la_int[7] = 0;
        x->la_int[8] = 0;
        x->la_int[9] = 0;
        x->frame = 0.0F;
        x->ground = 1;
        hitbox_clear_all(&a->hit);
    }
}

// After its hits (brawl_article.c Resolve): a thrown bike that struck goes straight up
void brawl_wbike_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (!wi_item(a) || x->la_int[3] != WI_THROWN || !x->connected) return;
    f32 k = brawl_itm_f(w, WI_KIND, 32, 0.0F), c = brawl_itm_f(w, WI_KIND, 33, 1.8F);
    x->speed[0] = -k * x->speed[0];
    x->gy[0] = k * x->gy[0] + c;
    x->connected = 0;
}

// The lying bike item's hit area: a sphere over its body (the probe's contact points are 6 to the front of its origin: the hit data of its model is not read, so the sphere
// is a fit of the two contacts of sp_items_bike_break; divergence brawl.item.bike-hurt)
bool brawl_wbike_hurt(const World *w, const Entity *a, Vec3 *c, f32 *r)
{
    (void)w;
    const BrawlArtExt *x = brawl_cart(a);
    if (!wi_item(a) || x->la_int[3] != BRAWL_WITEM_REST || !x->ground) return false;
    *c = v3(a->posture.pos.x + 6.0F * (f32)a->posture.facing, a->posture.pos.y + 1.0F, 0.0F);
    *r = 6.0F;
    return true;
}

// ref: itDamageTransactorImpl::damageItem (0x809BDEA0): the hit's damage off its life (LA-Float[6], from ItmParam f[41]); at 0.001 or less RA-Bit 2 is set and it breaks: the
// hit's hitlag, then the end (status 6, the pieces ItmWarioBikeA..E made then are not made here: divergence brawl.item.bike-pieces)
void brawl_wbike_hit(World *w, Entity *a, f32 damage, s32 hitlag)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    x->hitlag = (s16)hitlag;
    if (x->la_float[2] <= 0.0F) return;
    f32 left = x->la_float[2] - damage;
    if (left <= 0.001F) {
        x->la_float[2] = 0.0F;
        x->la_int[15] = 1;   // (its state is the Break's from the next tick: the hit's own row still reads the lying item)
    } else {
        x->la_float[2] = left;
    }
}

// The thrown bike's own speed damage (brawl_article.c art_hit_damage)
f32 brawl_wbike_item_damage(const BrawlArtExt *x) { return x->la_float[0]; }

// --- Wheelie ---------------------------------------------------------------------------------------------------------------------

// The bike's body as the wheelie turns it about its rear axle (the probe's y against the pitch fits 10.3 of origin ahead of the rear axle (the wheel is 5.5: Utility::execMapCorrection's
// 5.5 * the bike's scale), within 0.3 of it; the game places the bike by a ray under the rear wheel, Utility::execMapCorrection 0x8108d824, with the model's wheel nodes 17 / 23)
#define WH_AHEAD 10.3F
#define WH_RADIUS 5.5F

// ref: Wheelie::execStatus (0x8108fa90) and execFixPos (0x8108fc40), Utility::execMapCorrection for the place: the pitch falls by +0x64 a frame and
// rises by +0x60 times the stick (up to +0x5c); the frames it is at the top are counted (RA-Basic 2), and a bike at the lowest speed that has been
// held at the top for +0x70 frames tips over: status 13, the item. The wheelie ends (Drive) once the pitch has gone under zero, and when the rear
// wheel has no floor. Divergence brawl.wario.bike-wheelie: the slope hop (ground angle jump over +0x48), the contact interrupts to Bump and the
// 15-frame wait (IC 24002) are not made; the end at pitch < 0 is read off the probe (the interrupt that takes it back is not understood)
static void wheelie_step(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->ra_float[0] < 0.0F) {   // (the status interrupts are tested before the update: the pitch of the tick before)
        f32 gy;
        if (floor_under(w, a->posture.pos, &gy) >= 0) a->posture.pos.y = gy;   // (down on its wheels in the same tick)
        brawl_art_change_status(w, a, BS_DRIVE);
        return;
    }
    f32 sy = x->ra_float[9], top = P(w, a, P_PITCH_MAX);   // (one tick old: the pitch keeps rising for the tick after the stick is let go)
    f32 p = x->ra_float[0] - P(w, a, P_PITCH_REST);
    if (sy > 0.0F) {
        p += P(w, a, P_PITCH_UP) * sy;
        if (p > top) p = top;
    }
    x->ra_float[0] = p;
    x->ra_float[8] = -p;
    x->accel[0] = x->accel[1] = 0.0F;
    x->ra_int[2] = p >= top ? x->ra_int[2] + 1 : 0;
    // the place: the rear axle's floor, the body turned about it
    f32 sn, cs, f = (f32)a->posture.facing, fy;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(p), &sn, &cs);
    f32 rear = a->posture.pos.x - f * (WH_AHEAD * cs + WH_RADIUS * sn);
    if (floor_under(w, v3(rear, a->posture.pos.y, 0.0F), &fy) < 0) {   // (RA-Bit 5 off: the rear wheel is over the edge)
        rb_set(x, RB_AIR, true);
        x->gy[0] = 0.0F;
        brawl_art_change_status(w, a, BS_DRIVE);
        return;
    }
    a->posture.pos.y = fy + WH_RADIUS * (1.0F - cs) + WH_AHEAD * sn;
    f32 spd = sm_absf(x->speed[0]);
    // (the game measures the speed with an approximate square root: a bike at exactly the lowest speed is under it)
    if (spd < P(w, a, P_MIN_SPEED) + 0.0001F && x->ra_int[2] >= PI(w, a, P_WHEELIE_FRAMES)) brawl_art_change_status(w, a, BS_ITEM);
}

static void wbike_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    s32 st = x->status;
    if (st == BS_DRIVE) {
        drive_fixpos(w, a);
        if (x->status == BS_DRIVE) {
            drive_counter(w, a);
            bike_smoke_tick(w, a);
        }
    } else if (st == BS_WHEELIE) {
        wheelie_step(w, a);
        if (x->status == BS_WHEELIE) drive_counter(w, a);
    } else if (st == BS_ESCAPE || st == BS_DOWN) {
        bike_smoke_tick(w, a);
        if (st == BS_DOWN) down_end(w, a);
        else escape_end(w, a);
    } else if (st == BS_ITEM) {
        // The Item status made the item (kind 1092; the probe's reset_wario_bike, sp_wario_bike_eat). The bike article goes on as it: the tick after the
        // status it is the item (kind, id, rest state), and a rider-less item falls and rests (claim brawl.wario.bike-item, divergence brawl.wario.bike-left)
        if (!x->la_int[6]) {
            if (a->sm.frame < 1) return;   // (the status's own tick is still the bike's: the probe lists both)
            x->la_int[6] = 1;   // (the item; its kind is printed as 1092, the article's own kind keeps its data)
            x->la_float[2] = brawl_itm_f(w, WI_KIND, BIF_LIFE, 26.0F);   // (BaseItem::reset: LA-Float[6] = ItmParam f[41])
            // The rider still on it loses his link with the article (ftWarioCommon::notifyEventLink event 0): the fall, motions 496 / 503
            Entity *o = rider(w, a);
            s32 os = o ? brawl_ext(o)->status : 0;
            if (o && (os == 0x124 || os == 0x125 || os == 0x126 || os == 0x127 || os == 0x128 || os == 0x129 || os == 0x12A || os == 0x12D)) brawl_wario_bike_event(w, o, 2111, NULL);
            x->rot_x = 0.0F;
            // the bike's follow smoke (bike_follow) goes with the bike: in the game the article is removed for the item it makes, and its
            // effects with it (the fuzzer's fx_stuck rows: a parked bike's smoke drawn for good; claim brawl.wario.bike-smoke)
            if (x->ra_int[6] > 0) {
                f32 zf[16] = { 0 };
                s32 iv[16] = { x->ra_int[6] };
                brawl_gfx_event(w, a, 0x11150000u, zf, iv, 2);
                x->ra_int[6] = 0;
            }
            a->art.id = (u32)x->la_int[5];
            a->art.credit = -1;   // (the probe lists the item with no owner)
            x->la_int[3] = BRAWL_WITEM_REST;
            f32 bike_vx = x->speed[0], bike_vy = x->gy[0];
            x->speed[0] = x->speed[1] = x->accel[0] = x->accel[1] = 0.0F;
            x->gy[0] = 0.0F;
            hitbox_clear_all(&a->hit);
            f32 fy;
            x->la_int[7] = 0;
            x->la_int[8] = 1;
            if (floor_under(w, a->posture.pos, &fy) >= 0 && sm_absf(fy - a->posture.pos.y) < 1.0F) {
                a->posture.pos.y = fy + WITEM_REST + 0.13F;
                x->la_int[8] = 0;
                brawl_art_effect(w, a, 11u, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);   // (ef_common[11] DownSmoke by the item's script as it settles, the tick after its making: probes sp_wario_bike_bump / _knockoff)
            } else if (bike_vx != 0.0F && sm_absf(x->ra_float[8]) < 1.0F) {   // (a pitched bike's item, the wheelie's fall, starts at another node place: not made, brawl.wario.bike-wheelie)
                // ref: wnWarioBikeStatusUniqProcessItem::initStatus (0x81091FD4): the item is made at the bike's node 9 (0.52 ahead of the origin, 3.86 up, and 0.1
                // more off the floor) and takes the bike's speed (BaseItem::addSpeed). The probe's dropped bike item (sp_wario_bike_escape): the bike's 1.1 along and
                // its fall speed on its way; gravity 0.088, the fall at most 3.0 and 0.0025 less speed each tick (fits, claim brawl.wario.bike-item-fall)
                a->posture.pos.x -= 0.52F * (f32)a->posture.facing;
                a->posture.pos.y += 3.961F;
                x->speed[0] = bike_vx;
                x->gy[0] = bike_vy;
                x->la_int[9] = 1;
                x->la_int[10] = 1;   // (the game's item has had the tick of its making already: it steps once now)
            }
            x->ground = 1;
            if (x->la_int[10]) item_step(w, a);
        } else if (x->la_int[15]) {
            x->la_int[15] = 0;
            x->la_int[3] = WI_BROKEN;
            x->la_int[14] = 0;
            x->motion = 4;
            x->ground = 0;
            x->frame = 0.0F;
            x->rate = 0.0F;
        } else if (x->la_int[3] == BRAWL_WITEM_REST && x->hitlag > 0) {
            // (a hit it took holds it still; the count runs in the article's own update)
        } else if (x->la_int[3] == WI_BROKEN) {
            if (x->hitlag > 0) return;
            if (x->la_int[14]) {   // (its end: the tick after, it is gone)
                brawl_art_remove(w, a);
                return;
            }
            x->la_int[14] = 1;
            x->la_int[3] = WI_END;
        } else if (x->la_int[3] == WI_END) {
            brawl_art_remove(w, a);
        } else if (x->la_int[3] == WI_HELD && x->la_int[11]) {
            wi_to_hand(w, a);   // (carried: RHaveN of its holder)
        } else if (x->la_int[3] == WI_THROWN) {
            wi_flight(w, a);
        } else {
            item_step(w, a);
        }
        return;
    } else if (st == BS_TURN_START || st == BS_TURN_LOOP) {
        // TurnStart / TurnLoop's execStatus (0x810902C8): RA-Bit 3 once the speed has run out
        if ((a->posture.facing > 0 && x->speed[0] <= 0.0F) || (a->posture.facing < 0 && x->speed[0] >= 0.0F)) rb_set(x, RB_TURN_ZERO, true);
        x->ra_float[8] = -x->ra_float[0];
    } else if (st == BS_TURN_END) {
        x->ra_float[8] = -x->ra_float[0];
    }
    if (st != BS_ITEM) x->rot_x = x->ra_float[8];   // (drawn only: Posture.setRot(-pitch), about the bike's own origin)
    carry(w, a);
}

// The stick's up/down as the bike reads it: ra_float[9] is the last tick's, [10] the one before (the probe's wheelie lags the stick by one tick
// once it runs and by two to start; the turn reads it at once)
void brawl_wbike_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const Entity *o = rider(w, a);
    f32 now = o ? brawl_cext(o)->pad.stick[1] : 0.0F;
    wbike_fixpos(w, a);
    x->ra_float[10] = x->ra_float[9];
    x->ra_float[9] = now;
}

// --- statuses -----------------------------------------------------------------------------------------------------------------

// Link.sendEventParents(3, event) to the rider
static void to_rider(World *w, Entity *a, s32 event, s32 *reply)
{
    Entity *o = rider(w, a);
    if (o) brawl_wario_bike_event(w, o, event, reply);
}

// The status's initStatus / the previous one's exitStatus (the lifted wnWarioBikeStatusUniqProcess* classes)
void brawl_wbike_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    s32 prev = x->prev_status;
    if (status == BS_DRIVE) {
        // Start's exit (0x8108E9BC): on the ground the motion energy gets the start speed along the floor, its facing; the wheels (RA-Bit 4, 5, 6)
        // are all on the floor; in the air the start's air speed and a rise
        if (prev == BS_START) {
            Entity *o = rider(w, a);
            bool air = o && o->situation == SM_AIR;
            if (!air) {
                x->speed[0] = P(w, a, P_START_SPEED) * (f32)a->posture.facing;
                x->speed[1] = 0.0F;
                x->ra_bit |= (1u << 4) | (1u << 5) | (1u << 6);
                rb_set(x, RB_AIR, false);
            } else {
                x->speed[0] = P(w, a, P_START_AIR_X) * (f32)a->posture.facing;
                x->speed[1] = 0.0F;
                x->gy[0] = P(w, a, P_START_AIR_Y);
                x->ra_bit &= ~((1u << 4) | (1u << 5) | (1u << 6));
                rb_set(x, RB_AIR, true);
            }
        }
        // TurnEnd's exit into Drive (0x81090CBC): the bike turns round
        if (prev == BS_TURN_END) {
            a->posture.facing = -a->posture.facing;
            x->ra_float[0] = -x->ra_float[0];
            x->ra_float[8] = -x->ra_float[8];
            rb_set(x, RB_AIR, false);
        }
        // Drive's initStatus (0x8108EDF0): the rider is told (unless it came from his own request, RA-Bit 0)
        if (rb(x, RB_EVENT_START)) rb_set(x, RB_EVENT_START, false);
        else to_rider(w, a, 2104, NULL);
        rb_set(x, 2, false);
        rb_set(x, 12, true);
        if (prev == BS_WHEELIE) x->ground = !rb(x, RB_AIR);
        if (prev != BS_WHEELIE) rb_set(x, RB_FIRST, true);   // (the wheelie's kinetic type goes on: its speed is kept)
        if (prev != 3 && prev != 14) rb_set(x, RB_ATK_OFF, false);
        x->ra_int[4] = 0;
        return;
    }
    switch (status) {
    case BS_TURN_START: {   // TurnStart's initStatus (0x81090188): the rider says (IC 23176, his rank: 0) how steady the bike is; a roll can
                            // make it fall over (TurnDown, not made here), then he is sent into his turn (2106)
        s32 z = 0;
        to_rider(w, a, 2113, &z);
        s32 t2 = x->ra_int[0];
        s32 r = (s32)rng_gameplay(w, entity_index(w, a), "wbike_turn", (u32)PI(w, a, P_TURN_ROLL));
        if (t2 + (4 - z) + 1 <= r + 1) {
            if (t2 + 1 >= PI(w, a, P_TURN_LIMIT)) rb_set(x, RB_TURN_FALL, true);
        } else {
            rb_set(x, RB_TURN_FALL, true);
        }
        x->ra_int[0] = t2 + 1;
        rb_set(x, RB_TURN_ZERO, false);
        to_rider(w, a, 2106, NULL);
        break;
    }
    case BS_WHEELIE: x->ground = 0; to_rider(w, a, 2105, NULL); break;   // (Wheelie::initStatus 0x8108f9f8; the kinetic type 34 is the speed going on as it is)
    case BS_TURN_LOOP: to_rider(w, a, 2107, NULL); break;
    case BS_TURN_END: to_rider(w, a, 2108, NULL); break;
    case BS_ITEM: x->la_int[5] = (s32)brawl_world(w)->item_serial++; break;   // (the item's id: it is the next item made)
    case BS_BUMP: to_rider(w, a, 2110, NULL); break;   // (Bump's initStatus 0x810914C4)
    case BS_DOWN: to_rider(w, a, 2111, NULL); break;   // (Down's initStatus: the rider is told; a rider already in SpecialSEscape ignores it)
    case BS_TURN_DOWN: to_rider(w, a, 2109, NULL); break;   // (TurnDown's initStatus 0x81090F1C: the rider is sent into his fall; claim brawl.wario.bike-turndown)
    default: break;
    }
}

bool brawl_wbike_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v)
{
    (void)pr, (void)np;
    BrawlArtExt *x = brawl_art(a);
    if ((req & 0xFFFF) == 0x01) {   // the motion has ended
        const BrawlArticleDef *d = brawl_art_def(w, a);
        bool ended = false;
        if (d && x->motion >= 0 && x->motion < BRAWL_ART_SUBS && x->motion < d->nsubs && d->clip[x->motion]) {
            f32 len = world_clip(w, d->clip[x->motion])->length;
            bool loop = (d->sub_flags[x->motion] & 0x02) != 0;
            ended = !loop && x->frame >= len;
        }
        *v = ended;
        return true;
    }
    return false;
}

// An event the rider sent his parent bike (Link.sendEventParents(6, event))
void brawl_wbike_event(World *w, Entity *a, s32 event, f32 v0, f32 v1)
{
    BrawlArtExt *x = brawl_art(a);
    (void)v0, (void)v1;
    if (event == 1109) {   // ftWarioStatusUniqProcessSpecialSStart::exitStatus: the start is over, on to Drive
        Entity *o = rider(w, a);
        if (o) {
            a->posture.pos = o->posture.pos;
            a->posture.facing = o->posture.facing;
        }
        rb_set(x, RB_EVENT_START, true);
        brawl_art_change_status(w, a, BS_DRIVE);
        x->fresh = 1;   // (the change comes within the rider's tick: the bike's own update for this tick has passed in the game)
    } else if (event == 1110) {   // Wario jumps off (his SpecialSEscape begins): the bike goes to Escape
        brawl_art_change_status(w, a, BS_ESCAPE);
    } else if (event == 1113) {   // the rider took a hit of middling knockback: the bike bumps, frozen for the hit's frames (the rider is told by Bump's initStatus)
        brawl_art_change_status(w, a, BS_BUMP);
        x->hitlag = (s32)v0;
    } else if (event == 1111) {   // the rider's launch (SpecialSEscape's counter): the bike goes to Down, which rolls on as the Escape did, to the item
        brawl_art_change_status(w, a, BS_DOWN);
    }
}
