// sm4sh_msc_sys_s4s.c — Sonic's specials (task PB-S4-SONIC): the rules the game's code holds beside his MSC, bound from the Cemu systrace and
// traces of tests/sm4sh/sp_sonic_*.txt. Tried before the shared table, only for Sonic. Each rule names the recording that showed it; the claims
// are in research/sm4sh/claims.toml (sm4sh.sonic.*).
//
// Sonic's statuses (the MSC's table, first = 0x152): +0 SpecialN start and spin, +5 0x157 / +6 0x158 / +7 0x159 the homing flight, +8 0x15A
// rebound, +9 0x15B landing, +10 0x15C cancel, +11 0x15D hit; +1 0x153 SpecialS start, +12 0x15E hold, +13 0x15F, +14 0x160 the dash,
// +15 0x161, +16 0x162 turn, +17 0x163, +18 0x164 end; +2 0x154 SpecialHiSquat, +19 0x165 SpecialHi; +3 0x155 SpecialLw start,
// +20 0x166 hold, +21 0x167 end. (+4 0x156 and +22 0x168 are the Final Smash's.)
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

#define HOMING_HIT_BRAKE 0.45F   // the hit's rise brakes by this while its counter runs (no column holds it: 4.5 / 10, fitted on one recording)
// Spin Dash's private work (status floats the MSC never reads: it reads only float 6, the charge): sf[2] the hop's speed the slide keeps, sf[5]
// the hop's hit or the hop off the floor's end, sf[4] the slide's ticks or that hop's
#define DASH_HOP_HIT 1.0F
#define DASH_EDGE 2.0F
#define DASH_HIT_COUNT 12
#define DASH_HOP_HIT_SLIDE 0.349F
#define CHARGE_CAP 60.0F   // Spin Charge's counter cap, its Lw row's column 2 (the release reads the S row: from_charge)
#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

enum {
    ST_S_HOLD = 12, ST_S_DASH = 14, ST_S_HIT_HOP = 15, ST_S_TURN = 16, ST_S_END = 18,
    ST_HOMING_FLY = 7, ST_HOMING_LOCK = 6, ST_REBOUND = 8, ST_HOMING_HIT = 11,
    ST_HI_SQUAT = 2, ST_LW_START = 3, ST_HI = 19, ST_LW_HOLD = 20, ST_LW_END = 21,
};

bool sm4sh_msc_s4s_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return !strcmp(sm4sh_char(w, e)->base.name, "sonic");
}

static s32 rel(const World *w, const Entity *e)
{
    return sm4sh_cext(e)->status - sm4sh_char(w, e)->msc_first;
}

// A column of the running special's vl row (the MSC reads these as kind 4..8 parameters).
static f32 col(World *w, Entity *e, u32 k) { return sm4sh_work_float(w, e, 0x08000000u | k); }

// The nearest other fighter in play (the lock-on's target), its position raised to its middle; NULL when none.
static const Entity *nearest_target(World *w, const Entity *e, f32 *dist)
{
    const Entity *best = NULL;
    f32 bd = 0.0F;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || o->fighter.role != SM_BODY_LEADER) continue;
        f32 dx = o->posture.pos.x - e->posture.pos.x, dy = o->posture.pos.y + 9.0F - e->posture.pos.y, d = sm_sqrtf(dx * dx + dy * dy);
        if (!best || d < bd) best = o, bd = d;
    }
    if (dist) *dist = bd;
    return best;
}

// The system line's tick, before the MSC's own: Spin Charge's hold counter. The hold (0x166) leaves when status float 7 is down to column 6
// of the Lw row (its main compares them); no native or script writes the float: it starts at column 0 (25) when the hold begins (read 25.0 on that tick) and falls
// by column 3 (0.8) a tick (sp_sonic_lw_hit: 17.8 read at 400, 6.6 at 414, the status over at 415; claim sm4sh.sonic.charge-counter).
void sm4sh_msc_s4s_exec(World *w, Entity *e)
{
    if (!sm4sh_msc_s4s_fighter(w, e)) return;
    Sm4shExt *x = sm4sh_ext(e);
    if (rel(w, e) == 0) {
        // the Homing Attack's lock-on: when the spin has run the minimum (status float 8 at column 4, 18) a target within column 28 (75) of him sets
        // status flag 13, which picks the lock-on flight (0x158) over the plain one (0x159) (sp_sonic_n_mid: set at 362, 17 ticks in, Fox 65 away;
        // sp_sonic_n_hit, 120 away: never; the range is a fit; claim sm4sh.sonic.lock-on)
        f32 d;
        if (sm4sh_work_float(w, e, 0x01000008u) >= col(w, e, 4) && !sm4sh_sflag(x, 13) && nearest_target(w, e, &d) && d <= col(w, e, 28)) sm4sh_sflag_set(x, 13, true);
    }
    // a hit in the Spin Dash's hop takes column 26 (0.3) off the control energy and 12 off the dash's counter (int 4) at once, in the hit's stop
    // (the sweep's sonic sp_s 383: 1.58 -> 1.26, 102 -> 89; sp_s_air 400: 1.48 -> 1.16, 97 -> 84); the slide it lands in starts slower (below)
    if (rel(w, e) == ST_S_DASH && x->mw.sit0 == 0x6D && x->inflicted && x->sf[5] == 0.0F) {
        x->sf[5] = DASH_HOP_HIT;
        x->en[S4_KE_CONTROL].speed[0] -= col(w, e, 26) * (f32)e->posture.facing;
        x->mw.sint[4] -= DASH_HIT_COUNT;
    }
    if (rel(w, e) == ST_S_DASH && x->motion == 0x279) {   // the hop is intangible on its motion's frames 0 .. 5 (sp_sonic_s_tap 396 .. 401)
        if (x->frame < 4.5F) e->hit.body.state = (u8)(SM_HURT_NORMAL + 2);
        else if (e->hit.body.state == SM_HURT_NORMAL + 2) e->hit.body.state = SM_HURT_NORMAL;
    }
    if (rel(w, e) == ST_LW_HOLD) {
        x->mw.charge_hold = x->sf[7];
        x->sf[7] -= col(w, e, 3);
        // each press of B adds column 7 (17), up to column 2 (60) (sp_sonic_lw_mash 392: 25 - 0.8 + 17 = 41.2, read off the rate; 404: 60; claim
        // sm4sh.sonic.charge-mash)
        if (x->pad.trigger & 0x2u) {
            x->sf[7] += col(w, e, 7);
            if (x->sf[7] > col(w, e, 2)) x->sf[7] = col(w, e, 2);
        }
        // the spin's animation rate follows the counter: column 5 (0.3) + 0.045 x the counter, 1.389 at 24.2 .. 0.597 at 6.6 (the 0.045 is
        // fitted: no parameter holds it; sp_sonic_lw_hit 392 .. 414; claim sm4sh.sonic.charge-rate)
        x->rate = col(w, e, 5) + 0.045F * x->sf[7];
    }
}

// The dash entered again out of its turn (0x162 -> 0x160): no hop, the counter goes on
static bool from_turn(const World *w, const Entity *e)
{
    return rel(w, e) == ST_S_DASH && sm4sh_cext(e)->prev_status == sm4sh_char(w, e)->msc_first + ST_S_TURN;
}

// The dash let go into out of Spin Charge (0x166 -> 0x160): no hop, the slide at once, the side special's parameter row (its int 4 at the S row's
// column 16, 110: read 109 at sp_sonic_lw_release 398; the Lw row has 15 columns)
static bool from_charge(const World *w, const Entity *e)
{
    return rel(w, e) == ST_S_DASH && sm4sh_cext(e)->prev_status == sm4sh_char(w, e)->msc_first + ST_LW_HOLD;
}

// Sonic's own kinetic types hold their speeds in the stop energy (energy 3) and move them by hand: nothing brakes it by itself.
static Sm4shEnergy *own_stop(Entity *e)
{
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_STOP];
    en->accel[0] = en->accel[1] = 0.0F;
    en->brake[0] = en->brake[1] = 0.0F;
    en->stable[0] = en->stable[1] = -1.0F;
    en->limit[0] = en->limit[1] = -1.0F;
    return en;
}

// The hop off the floor's end rolls its motion (SpecialSDashLw, 360 frames a turn) by the control energy's speed, column 21 / column 19 (50 / 1.8)
// frames a unit (the sweep's sonic sp_s 406 .. 419: rate 32.78 at 1.18, 32.22 at 1.16; claim sm4sh.sonic.dash-edge)
static f32 edge_rate(World *w, Entity *e)
{
    return sm4sh_ext(e)->en[S4_KE_CONTROL].speed[0] * (f32)e->posture.facing * col(w, e, 21) / col(w, e, 19);
}

// The Spin Dash's turn (0x162) takes the speed it began at, v0, to -column 38 (0.9) x v0 over its motion (SpecialSTurn, 35 frames): it loses
// (1 + column 38) / 35 x v0 a tick, 0.0542857 of it (sp_sonic_s_turn 425 .., s_turn_short 414 .., s_turn_full 462 .., 520 ..: 3.4208 -> 3.2351, 2.4748 ->
// 2.3405, 4.2568 -> 4.0257, -3.7188 -> -3.5169; claim sm4sh.sonic.dash-turn)
static f32 turn_rate(World *w, Entity *e)
{
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, 0x24D);
    const f32 len = m && m->end > 1.0F ? m->end : 35.0F;
    return (1.0F + col(w, e, 38)) / len;
}

// Every energy off but the ground movement and the ones asked for, and no speed left in the others.
static void only(Entity *e, u32 keep)
{
    Sm4shExt *x = sm4sh_ext(e);
    for (int i = 0; i < S4_KE_COUNT; i++) {
        if (i == S4_KE_DAMAGE || i == S4_KE_GROUND_MOVEMENT || i == S4_KE_JOSTLE || i == S4_KE_ENV_WIND) continue;
        bool on = (keep >> i & 1) != 0;
        sm4sh_energy_enable(e, i, on);
        if (!on) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    }
}

// Before the energies move (sm4sh_kinetics_update): Sonic's own kinetic types, one tick of each.
void sm4sh_msc_s4s_kinetics(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 r = rel(w, e);
    f32 lr = (f32)e->posture.facing;
    if (r == ST_S_DASH) {
        Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
        if (x->mw.sit0 == 0x6D) {   // the hop: the control energy keeps its facing-signed speed, braking by column 13 (0.02) a tick down from the
            // stable speed column 15 (2.0) (a brake larger than the excess takes it there at once: 4.7 -> 2.0, 1.72 -> 1.70)
            f32 v = ce->speed[0] * lr, st = col(w, e, 15), a = col(w, e, 13);
            // (the hop off the floor's end, 0x249: column 13 for its first step, column 41 (0.025) after; the sweep's sonic sp_s 406 .. 409, sp_sonic_s_hit
            // 474 .. 477: 1.18, 1.16, 1.135, 1.11; claim sm4sh.sonic.dash-edge)
            if (x->sf[5] == DASH_EDGE) {
                x->sf[4] += 1.0F;
                if (x->sf[4] >= 2.0F) a = col(w, e, 41);
                if (x->sf[4] == 1.0F) sm4sh_hit_clear_attacks(e);   // (its box is gone from its second tick: the sweep's sonic sp_s 407, sp_sonic_s_hit 475)
            }
            // (with the stick held the brake gives way to its push, column 17 (0.06) x the stick ahead: the playtest's stick back through the
            // hop, sp_sonic_s_player 400 .., aturn 397 ..: -0.06 a tick; sp_sonic_s_hop_stick 397 ..: +0.06, -0.03 for the stick at -0.5;
            // claim sm4sh.sonic.hop-steer)
            const f32 sx = x->pad.stick[0] * lr;
            if (sx != 0.0F && x->sf[5] != DASH_EDGE) a = -col(w, e, 17) * sx;
            if (x->status_frame >= 1) {
                v -= a;
                if (v > st) v = st;
                if (v < 0.0F) v = 0.0F;   // (the brake stops at 0: the sweep's sonic sp_s 454)
                ce->speed[0] = v * lr;
            }
            if ((x->sf[5] == DASH_EDGE || from_charge(w, e)) && x->motion == 0x249) x->rate = edge_rate(w, e);   // (and let go in the air out of the charge: 47.78 at 1.72, sp_sonic_lw_jump 416)
            if (x->sf[5] != DASH_EDGE) x->sf[2] = v;   // (the hop's speed, kept through the slide for a run off the floor's end)
        } else if (x->mw.sit0 == 0x6C) {   // the slide: column 12 (0.012) a tick; a contact takes 0.3 off for two ticks, 0.1 a tick after the stop
            Sm4shEnergy *en = own_stop(e);
            x->sf[4] += 1.0F;
            if (x->status_frame >= 1) {
                f32 d = col(w, e, 12);
                if (x->inflicted) d += x->sf[3] < 2.0F ? 0.3F : 0.0F;
                if (x->inflicted) x->sf[3] += 1.0F;
                en->speed[0] -= d * lr;
            }
            // the slide's box (the script's 7) deals by the speed from the second tick: column 22 (6) up to column 23 (7.7) as the speed goes from
            // column 19 (1.8) to column 14 (4.7), 6.4308 / 6.9642 / 7.5739 at 2.535 / 3.445 / 4.485 (sp_sonic_s_turn_short 409, s_turn 423, s_turn_full
            // 443) and 6.879 at 3.3 back out of the turn (sp_sonic_s_turn 461); claim sm4sh.sonic.slide-damage
            if (x->sf[4] >= 1.0F && e->hit.hb[0].state && e->hit.hb[0].damage > 0.0F) {
                const f32 v = en->speed[0] * lr, lo = col(w, e, 19), hi = col(w, e, 14);
                f32 d0 = col(w, e, 22), d1 = col(w, e, 23);
                if (from_charge(w, e)) {   // (out of Spin Charge from its Lw row's columns 11 (2) to 12 (3) over the same speeds: 2.33606 at 2.77458,
                    // 2.54227 at 3.37258, exact; sp_sonic_lw_release 399, _release2 403; claim sm4sh.sonic.charge-release)
                    x->mw.special = 3;
                    d0 = col(w, e, 11), d1 = col(w, e, 12);
                    x->mw.special = 1;
                }
                if (hi > lo) e->hit.hb[0].damage = d0 + (d1 - d0) * ((v < 0.0F ? -v : v) - lo) / (hi - lo);
            }
        }
    }
    if (r == ST_S_TURN && x->kinetic_type == 0x6E && x->status_frame >= 1) {   // the turn: see its kinetic type below
        Sm4shEnergy *en = own_stop(e);
        en->speed[0] -= x->mw.dash_turn_v0 * turn_rate(w, e);
    }
    if (r == ST_S_END && x->mw.sit0 == 0x72) {   // the jump out of the dash: the control energy as the hop's, down from the stable speed column 46 (2.5)
        Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
        // (the brake only with the stick let go: held, his own air control moves it, 0.01 + 0.04 x the stick: sp_sonic_s_player 412 ..: 0.05,
        // 0.044, 0.025 a tick for the stick back at 1, 0.85, 0.375; claim sm4sh.sonic.hop-steer)
        if (x->status_frame >= 1 && x->pad.stick[0] == 0.0F) {
            f32 v = ce->speed[0] * lr - col(w, e, 13), st = col(w, e, 46);
            if (v > st) v = st;
            ce->speed[0] = v * lr;
        }
    }
    if (r == 0 && x->en[S4_KE_STOP].speed[0] != 0.0F) {   // the carried speed brakes by the factor column 3 a tick
        if (x->status_frame >= 1) x->en[S4_KE_STOP].speed[0] *= col(w, e, 3);
    }
    if (r == ST_HOMING_HIT && x->mw.sint[4] <= 0) sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));   // (the hit's rise, its counter run out)
    if (r == ST_HOMING_LOCK && x->status_frame >= 1) {   // pursuit: aimed at the target again each tick
        Sm4shEnergy *en = own_stop(e);
        f32 d;
        const Entity *t = nearest_target(w, e, &d);
        if (t) {
            f32 dx = t->posture.pos.x - e->posture.pos.x, dy = t->posture.pos.y + 9.0F - e->posture.pos.y, l = sm_sqrtf(dx * dx + dy * dy);
            if (l > 0.0F) en->speed[0] = col(w, e, 8) * dx / l, en->speed[1] = col(w, e, 8) * dy / l;
        }
    }
    if (r == ST_HOMING_FLY) {   // the flight at its speed for column 23 (6) ticks, then each component falls by column 24 (0.1) a tick
        Sm4shEnergy *en = own_stop(e);
        if (x->status_frame >= (u32)col(w, e, 23))
            for (int i = 0; i < 2; i++) {
                f32 d = col(w, e, 24), v = en->speed[i];
                en->speed[i] = v > d ? v - d : v < -d ? v + d : 0.0F;
            }
    } else if (r == ST_REBOUND) {   // up at column 14 falling by column 16, forward at column 13 falling by 0.01
        Sm4shEnergy *en = own_stop(e);
        if (x->status_frame >= 1) {
            f32 d = 0.01F, v = en->speed[0];
            en->speed[0] = v * lr > d ? v - d * lr : 0.0F;
        }
    }
    if (r == ST_HI_SQUAT) {
        // the squat (kinetic type 0x74) leaves the ground on its second tick: the stop energy shows (0, 10.5) for that tick and moves
        // him by it, 0 again after; the 10.5 is the spring's height (its parameter row, vl group 16 column 2) (sp_sonic_hi_spring 381,
        // hi_air 366; claim sm4sh.sonic.hi-squat)
        const Sm4shChar *ch = sm4sh_char(w, e);
        f32 j = ch->nvl > 16 && ch->vl[16].per > 2 ? sm4sh_vl(w, e, ch, 16, 2) : 10.5F;
        x->en[S4_KE_STOP].speed[0] = 0.0F;
        x->en[S4_KE_STOP].speed[1] = x->status_frame == 1 ? j : 0.0F;
    } else if (r == ST_HI) {
        // the rise (kinetic type 0x73): gravity's energy starts at column 2 (8.2; 0.95 of it, column 3, in the air) and brakes by column 1 (1.0)
        // for the first column 5 - 1 (5) ticks, then falls by the gravity (0.09) (sp_sonic_hi_spring 384..: 7.2 6.2 .. 3.2, 3.11, 3.02; claim sm4sh.sonic.hi-rise)
        if (x->status_frame >= (u32)col(w, e, 5)) sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
    }
}

static Sm4shEnergy s_save[S4_KE_COUNT];

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4s(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4s_fighter(c->w, c->e)) return false;
    // (the energies as they were before change_kinetic: an air special's type 0 / 1 keeps gravity and control as they run, see the post hook)
    if ((id == 0x10 && n >= 2 && a[0] == 0) || (id == 0x18 && n >= 3 && a[0] == 5)) memcpy(s_save, sm4sh_ext(c->e)->en, sizeof s_save);
    // EffectModule requests: the engine draws no Smash 4 effects; the game answers a handle, nothing reads it (sp_sonic_n_hit 409)
    if (id == 0x1C) {
        *ret = 0;
        return true;
    }
    // StatusModule selector 0xD (asked at a status change): -1, as the other fighters' specials answer (claim sm4sh.msc.prev-status-end)
    if (id == 0x18 && n >= 1 && a[0] == 0xD) {
        *ret = 0xFFFFFFFFu;
        return true;
    }
    // status flag 0x21000011 reads 1 on the Spin Dash's first tick (no script of the move sets it: sp_sonic_s_tap 396, 57578; the dash's start
    // reads it to take the hop)
    if (id == 0x16 && n >= 2 && a[0] == 0x10 && a[1] == 0x21000011 && rel(c->w, c->e) == ST_S_DASH && sm4sh_cext(c->e)->status_frame == 0) {
        *ret = !from_turn(c->w, c->e) && !from_charge(c->w, c->e);   // (0 out of the turn: the slide at once, sp_sonic_s_turn 460, 57578 -> 0; and out of the charge, sp_sonic_lw_release 398)
        return true;
    }
    // status flag 13 reads 1 as the dash begins out of Spin Charge (sp_sonic_lw_release 398, 57485: the charge's flag, set by no script; the dash
    // keeps its status int 6 at 0 for it)
    if (id == 0x16 && n >= 2 && a[0] == 0x10 && a[1] == 0x2100000D && from_charge(c->w, c->e) && sm4sh_cext(c->e)->status_frame == 0) {
        *ret = 1;
        return true;
    }
    // AttackModule::set_power(box, power): added to that box's damage (the flight's box 0, 5 + 7 = 12 at full charge: sp_sonic_n_hit 413)
    if (id == 0x2E && n >= 3 && a[0] == 0x271E) {
        f32 add;
        memcpy(&add, &a[2], sizeof add);
        if (a[1] < SM_HITBOXES && c->e->hit.hb[a[1]].state) c->e->hit.hb[a[1]].damage += add;
        *ret = 1;
        return true;
    }
    // AttackModule 0x2726: whether this status's attacks made a contact (the flight turns into the hit status on it)
    if (id == 0x2E && n >= 1 && a[0] == 0x2726) {
        *ret = sm4sh_cext(c->e)->inflicted != 0;
        return true;
    }
    // KineticModule 0x5 (energy 2): 0 in every call of the dash (sp_sonic_s_jump 430 .. 584)
    if (id == 0x10 && n >= 2 && a[0] == 5) {
        *ret = 0;
        return true;
    }
    // (WorkModule 0x1b on the transition terms 0x1e00002b / 2c, unbound statements of the Spin Dash's hold: nothing)
    if (id == 0x16 && n >= 2 && a[0] == 0x1B) {
        *ret = 0;
        return true;
    }
    // the squat's status data: whether the move began in the air (its own set_situation(air) comes later in the same tick); the rise reads it
    if (id == 0x18 && n >= 1 && a[0] == 0x2713 && rel(c->w, c->e) >= 0 && rel(c->w, c->e) <= ST_LW_START) sm4sh_ext(c->e)->mw.air_start = c->e->situation != SM_GROUND;
    return false;
}

// The shared table ran the native and gave *ret; the kinetic types the MSC asks for (init_settings, sys 0x18 selector 5) are set up here after it.
void sm4sh_msc_sys_s4s_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    (void)ret;
    if (!sm4sh_msc_s4s_fighter(c->w, c->e)) return;
    World *w = c->w;
    Entity *e = c->e;
    Sm4shExt *x = sm4sh_ext(e);
    // Spin Charge in the air (change_kinetic 0x75, asked by the start's and the hold's air branch): gravity's energy at the fall speed from the
    // first tick, no brake, no root motion, the control energy on at 0 (the probe's mask 246; sp_sonic_lw_air 365: e1 -1.45 throughout)
    if (id == 0x10 && n >= 2 && a[0] == 0 && a[1] == 0x75) {
        // (the jump goes on under his gravity to the fall speed: 0.798 -> 0.708, 0.618 .. -1.45 at 414 through the start and the hold, stick held
        // down, sp_sonic_lw_jump 390; the fall speed at once when falling with the stick flicked down as for a fast fall, lw_air 365: -0.0115 ->
        // -1.45; claim sm4sh.sonic.charge-air-rise)
        const f32 vy = x->en[S4_KE_GRAVITY].speed[1];
        const bool dive = vy < 0.0F && x->pad.stick[1] <= sm4sh_cp(w, e, SM4SH_CP_DIVE_STICK_Y) && (f32)x->pad.flick[1] < sm4sh_cp(w, e, SM4SH_CP_DIVE_FLICK);
        if (!dive) {
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, vy);
            sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
            sm4sh_energy_param(e, S4_KE_GRAVITY, 1, sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED), 0.0F, true);
        } else {
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, -sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED));
            sm4sh_gravity_accel(e, 0.0F);
        }
        sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
        x->en[S4_KE_STOP].speed[0] = x->en[S4_KE_STOP].speed[1] = 0.0F;
        x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
        sm4sh_energy_enable(e, S4_KE_STOP, false);
        sm4sh_energy_enable(e, S4_KE_MOTION, false);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    }
    // (the edge hop's motion, asked after its type: its rate is the roll's from the change, sp_s 406)
    if (id == 0x12 && n >= 2 && a[0] == 1 && a[1] == 0x249 && rel(w, e) == ST_S_DASH && (x->sf[5] == DASH_EDGE || from_charge(w, e))) x->rate = edge_rate(w, e);
    // the homing spin's motion (0x219, after the start's three ticks) restarts the status counter the trace shows (sp_sonic_n_hit 383: 0)
    if (id == 0x12 && n >= 2 && a[0] == 1 && a[1] == 0x219 && rel(w, e) == 0) x->status_age = 0;
    // the dash's own types (change_kinetic from its main): 0x6D the hop out of the charge, 0x6C the slide it lands in
    if (id == 0x10 && n >= 2 && a[0] == 0 && (a[1] == 0x6D || a[1] == 0x6C)) {
        const u8 was = x->mw.sit0;
        x->mw.sit0 = (u8)a[1];
        f32 lr2 = (f32)e->posture.facing, charge = x->sf[6] > col(w, e, 2) ? col(w, e, 2) : x->sf[6];
        if (a[1] == 0x6D && was == 0x6C) {
            // the slide off the floor's end (the MSC's air branch, script_2326: SpecialSDashLw 0x249): gravity's energy from 0 at his gravity to his
            // fall speed, the control energy at the hop's speed the slide kept, at most column 20 less column 13 (1.48) (the sweep's sonic sp_s 406:
            // 1.18 from 1.18; sp_sonic_s_hit 474: 1.48 from 1.78; claim sm4sh.sonic.dash-edge)
            only(e, 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL);
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
            sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
            sm4sh_energy_param(e, S4_KE_GRAVITY, 1, sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED), 0.0F, true);
            sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            f32 v = x->sf[2], cap = col(w, e, 20) - col(w, e, 13);
            x->en[S4_KE_CONTROL].speed[0] = (v < cap ? v : cap) * lr2;
            x->en[S4_KE_CONTROL].brake[0] = 0.0F;
            x->en[S4_KE_CONTROL].stable[0] = -1.0F;
            x->mw.sit0 = 0x6D;
            x->sf[5] = DASH_EDGE;
            if (!x->mw.air_start) x->jump_count = 0;   // (leaving the floor takes no jump: jumps_used stays 0, sp_s 406 ..; the air dash's stays 1)
            x->sf[4] = 0.0F;
        } else if (a[1] == 0x6D) {   // gravity's energy up at column 10 (4.0) braking by column 4 (0.65) to the fall limit column 5 (2.4); the control
            // energy at column 14 (4.7), 1.72 for the shortest charge (the one recording of it: sp_sonic_s_tap 396)
            const f32 vy = x->en[S4_KE_GRAVITY].speed[1];
            if (!from_charge(w, e)) e->hit.body.state = (u8)(SM_HURT_NORMAL + 2);   // (the hop's first frames are intangible, see the system line)
            only(e, 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL);
            if (from_charge(w, e)) {   // (let go in the air out of Spin Charge: no hop, the fall goes on (-1.45 at 416 .. 417, sp_sonic_lw_jump; claim
                // sm4sh.sonic.charge-release)
                sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, vy);
                sm4sh_gravity_accel(e, sm4sh_fp(w, e, SM4SH_FP_GRAVITY));
                sm4sh_energy_param(e, S4_KE_GRAVITY, 1, sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED), 0.0F, true);
            } else {
                sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 10));
                sm4sh_gravity_accel(e, col(w, e, 4));
                sm4sh_energy_param(e, S4_KE_GRAVITY, 1, col(w, e, 5), 0.0F, true);
            }
            sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            x->en[S4_KE_CONTROL].speed[0] = (charge <= col(w, e, 1) ? 1.72F : col(w, e, 14)) * lr2;
            if (!x->mw.air_start) x->jump_count = 0;   // (a hop from the ground uses no jump: sp_sonic_s_tap 396, jumps_used 0)
            x->en[S4_KE_CONTROL].brake[0] = 0.0F;
            x->en[S4_KE_CONTROL].stable[0] = -1.0F;
            x->en[S4_KE_CONTROL].reset = S4_ENERGY_OWN;   // (the stick's push is the hop's own, not his air control: sm4sh_msc_s4s_kinetics)
        } else {   // the slide: the stop energy at 1.897 + 0.065 x the charge (2.547, 3.457, 4.107, 4.497 at 10, 24, 34, 40: fitted; claim sm4sh.sonic.slide-speed)
            only(e, 1u << S4_KE_STOP);
            x->en[S4_KE_CONTROL].speed[0] = 0.0F;
            own_stop(e)->speed[0] = (1.8968F + col(w, e, 8) * charge) * lr2;
            // back out of the turn the slide goes on at column 38 (0.9) x (v0 + column 36 (0.5) x the dash's counter (int 4) / its length,
            // column 16 (110)) (sp_sonic_s_turn 460: 0.9 x (3.42082 + 0.5 x 57 / 110) = 3.31192; s_turn_short 449: 2.44824 at 54; s_turn_full 497:
            // 3.99477 at 40; claim sm4sh.sonic.dash-turn)
            if (from_turn(w, e)) {
                f32 v0 = x->mw.dash_turn_v0 < 0.0F ? -x->mw.dash_turn_v0 : x->mw.dash_turn_v0;
                own_stop(e)->speed[0] = col(w, e, 38) * (v0 + col(w, e, 36) * (f32)x->mw.sint[4] / col(w, e, 16)) * lr2;
            }
            // out of Spin Charge at 1.9112 + column 8 (0.065) x the charge's counter scaled from its row's cap (Lw column 2, 60) to the side
            // special's (S column 2, 40): 2.78658 at 20.2, 3.38458 at 34.0 (sp_sonic_lw_release 398, _release2 402; the 1.9112 is fitted, the
            // slope exact; claim sm4sh.sonic.charge-release)
            if (from_charge(w, e)) own_stop(e)->speed[0] = (1.9112F + col(w, e, 8) * x->mw.charge_hold * col(w, e, 2) / CHARGE_CAP) * lr2;
            own_stop(e)->speed[1] = 0.0F;
            x->sf[3] = 0.0F;
            x->sf[4] = 0.0F;
            // after a hit in the hop the slide starts 0.349 slower and takes no further drop for that hit (the sweep's sonic sp_s 393: 2.198 against
            // 2.547; sp_s_air 412: 2.169, 0.029 less again: fitted on the first; claim sm4sh.sonic.dash-hop-hit)
            if (x->sf[5] == DASH_HOP_HIT) {
                own_stop(e)->speed[0] -= DASH_HOP_HIT_SLIDE * lr2;
                x->sf[3] = 2.0F;
                x->sf[5] = 0.0F;
            }
            // the slide keeps the MSC's situation word (int 5) at 2, so its leaving the floor runs the air branch (sp_sonic_s_hit 433: read 2)
            x->mw.sint[5] = 2;
            // the landing from the hop plays the dash's own motion (SpecialSDashHi) from its first frame; no native of the MSC asks for it
            if (x->motion == 0x279 || from_turn(w, e)) sm4sh_change_motion(w, e, 0x241, 0.0F, 1.0F);   // (kinds 0x279 SpecialSDashHop, 0x241 SpecialSDashHi; and out of the turn, sp_sonic_s_turn 460)
            if (from_charge(w, e)) sm4sh_change_motion(w, e, 0x245, 0.0F, 1.0F);   // (out of the charge its own ground roll, kind 0x245, at rate 1: sp_sonic_lw_release 398)
        }
    }
    // the motion change that keeps the frame (the air hold landing into the ground hold) sets the rate back to 1 (sp_sonic_lw_air 377)
    if (id == 0x12 && n >= 2 && a[0] == 3 && rel(w, e) == ST_LW_HOLD) x->rate = 1.0F;
    s32 kt = id == 0x18 && n >= 3 && a[0] == 5 ? (s32)a[2] : id == 0x10 && n >= 2 && a[0] == 0 ? (s32)a[1] : -1;   // (init_settings' type, or change_kinetic's)
    if (kt >= 0) {
        bool air = x->mw.air_start != 0;
        // the dash's status int 4 starts at column 16 (110), its length: read 109 after the first decrement (sp_sonic_s_tap 396); nothing sets it
        if (id == 0x18 && from_charge(w, e)) x->mw.special = 1;   // (the side special's row from here: from_charge)
        if (id == 0x18 && rel(w, e) == ST_S_DASH && !from_turn(w, e)) x->mw.sint[4] = (s32)col(w, e, 16), x->mw.sint[6] = from_charge(w, e) ? 0 : 15;   // (out of the turn int 4 goes on: kept by the init, 58 -> 57 at s_turn 460)   // (status int 6 starts at 15: read 14 after the first decrement, 2 at 408; fitted)
        if (id == 0x18 && rel(w, e) == ST_LW_HOLD) x->sf[7] = col(w, e, 0);   // (the hold's counter starts here, before its first main reads it)
        switch (kt) {
        case 0x74:   // the squat: the stop energy alone (the probe's mask 248); an air start's fall is gone from the energies at once (hi_air 365)
            x->en[S4_KE_GRAVITY].speed[0] = x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
            x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
            sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_reset(w, e, S4_KE_STOP, 0, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            break;
        case 0x73: {   // the rise: gravity and control (mask 246)
            f32 v = col(w, e, 2) * (air ? col(w, e, 3) : 1.0F);
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, v);
            sm4sh_gravity_accel(e, col(w, e, 1));
            sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_STOP, false);
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            break;
        }
        case 0x64: {   // Homing Attack's rise: the stop energy up at column 1 (1.0), 0.8 (column 2) in the air; nothing else moves him
            f32 carry = s_save[S4_KE_MOTION].speed[0] + s_save[S4_KE_CONTROL].speed[0] + s_save[S4_KE_STOP].speed[0];
            only(e, 1u << S4_KE_STOP);
            Sm4shEnergy *en = own_stop(e);
            en->speed[0] = carry;   // (the speed he carried in, braking by the factor column 3 (0.78) a tick: sp_sonic_n_near 345: 0.3, 0.234, 0.183)
            en->speed[1] = col(w, e, e->situation == SM_GROUND ? 1 : 2);
            break;
        }
        case 0x69:   // the Spin Dash's hold on the ground: the stop energy backs him off by column 3 (-0.3) a tick
            only(e, 1u << S4_KE_STOP);
            own_stop(e)->speed[0] = col(w, e, 3) * (f32)e->posture.facing;
            own_stop(e)->speed[1] = 0.0F;
            break;
        case 0x6B:   // and in the air: with the fall going on
            only(e, 1u << S4_KE_STOP | 1u << S4_KE_GRAVITY);
            own_stop(e)->speed[0] = col(w, e, 3) * (f32)e->posture.facing;
            own_stop(e)->speed[1] = 0.0F;
            break;
        case 0: case 1:   // the air Spin Dash's start: gravity and control go on as they were (the fall -0.1, the stick's push), no root motion
            if (e->situation != SM_GROUND && rel(w, e) >= 0 && rel(w, e) <= 1) {
                x->en[S4_KE_GRAVITY] = s_save[S4_KE_GRAVITY];
                x->en[S4_KE_CONTROL] = s_save[S4_KE_CONTROL];
                only(e, 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL);
            }
            break;
        case 0x72: {   // the jump out of the dash (SpecialSSpin): gravity up at 2.8105, the control energy at the dash's speed (the stop energy's), 0.09 gravity
            f32 carry = s_save[S4_KE_STOP].speed[0] + s_save[S4_KE_CONTROL].speed[0];   // (out of the hop's landing tick the hop's speed across: sp_sonic_s_player 411, 1.0)
            x->mw.sit0 = 0x72;
            x->jump_count = 0;   // (the move's own main adds the jump, WorkModule 9 on 0x10000001: jumps_used 1, sp_sonic_s_jump 430)
            only(e, 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL);
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 2.81047821F);   // (one recording, charge 24: sp_sonic_s_jump 430; fitted)
            sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            x->en[S4_KE_CONTROL].speed[0] = carry;
            x->en[S4_KE_CONTROL].brake[0] = 0.0F;
            x->en[S4_KE_CONTROL].stable[0] = -1.0F;
            break;
        }
        case 6:   // the ground start of a special (Spin Charge, Spin Dash): the speed carried in goes to the stop energy, braking by the ground friction
            if (e->situation == SM_GROUND && rel(w, e) >= 1) {
                f32 carry = s_save[S4_KE_MOTION].speed[0] + s_save[S4_KE_CONTROL].speed[0] + s_save[S4_KE_STOP].speed[0];
                only(e, 1u << S4_KE_STOP);
                sm4sh_energy_reset(w, e, S4_KE_STOP, 0, carry, 0.0F);
                // (the Spin Dash's start brakes it by twice that, from its first tick: the playtest's walk into it, sp_sonic_s_player 383 ..: 3.032
                // -> 2.912, 2.792 ..; claim sm4sh.sonic.dash-start-brake)
                if (rel(w, e) == 1) {
                    Sm4shEnergy *st = &x->en[S4_KE_STOP];
                    st->brake[0] *= 2.0F;
                }
            }
            break;
        case 0x6E:   // the dash's turn: the stop energy alone at the speed the slide had, in the world's way (turn_rate)
            if (rel(w, e) == ST_S_TURN) {
                only(e, 1u << S4_KE_STOP);
                Sm4shEnergy *en = own_stop(e);
                en->speed[0] = s_save[S4_KE_STOP].speed[0];
                en->speed[1] = 0.0F;
                x->mw.dash_turn_v0 = en->speed[0];
            }
            break;
        case 0x33:   // the hover before the flight: nothing moves
            only(e, 0);
            break;
        case 0x68: {   // the lock-on flight: speed column 8 (5.6) at the target (a straight pursuit: the game's arc is steered by its own code, divergence sm4sh.sonic.homing-arc)
            only(e, 1u << S4_KE_STOP);
            Sm4shEnergy *en = own_stop(e);
            f32 d;
            const Entity *t = nearest_target(w, e, &d);
            f32 dx = t ? t->posture.pos.x - e->posture.pos.x : (f32)e->posture.facing, dy = t ? t->posture.pos.y + 9.0F - e->posture.pos.y : 0.0F;
            f32 l = sm_sqrtf(dx * dx + dy * dy);
            if (!(l > 0.0F)) l = 1.0F;
            en->speed[0] = col(w, e, 8) * dx / l;
            en->speed[1] = col(w, e, 8) * dy / l;
            break;
        }
        case 0x65: {   // the flight: speed column 19 (5) at column 21 (-50) degrees from the facing, down when nothing is locked
            only(e, 1u << S4_KE_STOP);
            Sm4shEnergy *en = own_stop(e);
            f32 sn, cs;
            sm4sh_sincos(col(w, e, 21) * 0.0174532925F, &sn, &cs);
            en->speed[0] = col(w, e, 19) * cs * (f32)e->posture.facing;
            en->speed[1] = col(w, e, 19) * sn;
            break;
        }
        case 0x67:   // the Homing Attack's hit (0x15D, set in the stop of its hit): gravity's energy up at column 18 (4.5) braking by 0.45 a tick while
            // the status's counter (int 4) runs, then by his gravity; the control energy at 0, braking by his air friction (the motion's game
            // script pushes him back: Add_Momentum(-0.7, 0)) (the sweep's sonic sp_n 397 .. 413: 4.5, 4.05 .. 0.9, then 0.81; -0.7, -0.69 ..;
            // claim sm4sh.sonic.homing-hit)
            only(e, 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL);
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 18));
            sm4sh_gravity_accel(e, HOMING_HIT_BRAKE);
            sm4sh_energy_reset(w, e, S4_KE_CONTROL, 0, 0.0F, 0.0F);
            break;
        case 0x66: {   // the rebound hop: up at column 14, forward at column 13
            only(e, 1u << S4_KE_STOP | 1u << S4_KE_GRAVITY);
            Sm4shEnergy *en = own_stop(e);
            en->speed[0] = col(w, e, 13) * (f32)e->posture.facing;
            en->speed[1] = 0.0F;
            sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, col(w, e, 14));
            sm4sh_gravity_accel(e, col(w, e, 16));
            break;
        }
        default: break;
        }
    }
}

// Spring Jump's air time (claim sm4sh.sonic.spring-once). SpecialHiSquat's main (script_2259) raises his instance flag 0x20000078 and counts the
// springs in int 0x10000086; while the flag is up his special checks (G35 in the air, G23 on the ground: script_2365) shut the up special once the
// count is past his param 0x17000008 (0: one spring) and the other three specials outright, and his air jump check (G43: script_2367) shuts the
// double jump. His own lines of the landings (Landing, LandingLight, LandingAttackAir, LandingFallSpecial: scripts 2374 .. 2381) lower the flag
// and zero the count; the sim runs those statuses in C, so they are kept here. sp_sonic_hi_again (a ground spring: B up, B, the jump in its air
// do nothing) and sp_sonic_hi_air_again (an air spring: B up, the jump, B forward do nothing; the landing at 471 lowers it).
#define SPRING_FLAG 0x20000078u
#define SPRING_COUNT 0x10000086u
#define SPRING_MAX 0   // (param 0x17000008: the systrace reads 0, sp_sonic_hi_spring 398)

bool sm4sh_msc_s4s_special_off(World *w, Entity *e, s32 k)
{
    if (!sm4sh_msc_s4s_fighter(w, e) || !sm4sh_work_flag(w, e, SPRING_FLAG)) return false;
    return k != 2 || sm4sh_work_int(w, e, SPRING_COUNT) >= SPRING_MAX + 1;
}

bool sm4sh_msc_s4s_jump_off(World *w, Entity *e)
{
    return sm4sh_msc_s4s_fighter(w, e) && sm4sh_work_flag(w, e, SPRING_FLAG);
}

// As a common status begins (sm4sh_msc_status_shift): the landings give the springs back; so do the KO and the revival (the game's instance work
// starts again with the new stock: not recorded).
void sm4sh_msc_s4s_status_shift(World *w, Entity *e, s32 status)
{
    if (!sm4sh_msc_s4s_fighter(w, e)) return;
    if (!(status >= S4ST_LANDING && status <= S4ST_LANDING_FALL_SPECIAL) && status != S4ST_DEAD && status != S4ST_REBIRTH) return;
    if (!sm4sh_work_flag(w, e, SPRING_FLAG) && !sm4sh_work_int(w, e, SPRING_COUNT)) return;
    // (Landing's and LandingLight's line, script_2375: with the flag up the landing plays motion 0x2D, LandingFallSpecial; sp_sonic_hi_air_again 471)
    if ((status == S4ST_LANDING || status == S4ST_LANDING_LIGHT) && sm4sh_work_flag(w, e, SPRING_FLAG)) sm4sh_change_motion(w, e, 0x2D, 0.0F, 1.0F);
    sm4sh_work_flag_set(w, e, SPRING_FLAG, false);
    sm4sh_work_flag_set(w, e, 0x20000079u, false);
    sm4sh_work_int_set(w, e, SPRING_COUNT, 0);
}
