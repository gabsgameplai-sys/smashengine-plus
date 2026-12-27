// brawl_ft_marth.c — Marth's specials (brawl_uniq.h): Shield Breaker (0x112 start, 0x117 loop, 0x118 / 0x119 end),
// Dancing Blade (0x113, 0x11A, 0x11B, 0x11C: one uniq process), Dolphin Slash (0x114), Counter (0x115, 0x11D hit).
// SpecialN's classes are in sora_melee.rel; SpecialS, SpecialHi and SpecialLw are ft_marth.rel's (module 106 in our
// dumps, named from the live vtables). Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against
// the Dolphin probe (tests/brawl/sp_marth_*). Constants: brawl_article.c kMarthParams (claim brawl.marth.params).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum {
    MARTH_SPECIAL_N_START = 0x112, MARTH_SPECIAL_S1 = 0x113, MARTH_SPECIAL_HI = 0x114, MARTH_SPECIAL_LW = 0x115,
    MARTH_SPECIAL_N_LOOP = 0x117, MARTH_SPECIAL_N_END = 0x118, MARTH_SPECIAL_AIR_N_END = 0x119,
    MARTH_SPECIAL_S2 = 0x11A, MARTH_SPECIAL_S3 = 0x11B, MARTH_SPECIAL_S4 = 0x11C, MARTH_SPECIAL_LW_HIT = 0x11D,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static s32 sit_kind(const Entity *e) { return air(e) ? 2 : 0; }   // Situation.getKind: 0 ground, 2 air
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static void la_on(BrawlExt *x, int n) { x->la_bit[n / 32] |= 1u << (n % 32); }
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }   // "+5 &= ~128"

static void clear_unable(BrawlExt *x, int id)
{
    BrawlEnergy *en = &x->en[id];
    en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
    off(x, id);
}

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// Attack.setPower for every live attack part (the uniq processes' power override at their fix position).
static void set_power(Entity *e, f32 power)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state != SM_HB_OFF) hb->damage = power;
    }
}

// --- Shield Breaker ---------------------------------------------------------------------------------------------

// The start's energies for its situation: the stop energy (air: mode 6, ground: mode 0) from the summed speed's x
// (times k), braking by IC 4001 with no acceleration or stable speed; in the air gravity from the rising speed only.
static void breaker_energies(World *w, Entity *e, f32 k, bool from_init)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    if (air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] * k, 0.0F);
        st->accel[0] = st->accel[1] = 0.0F;
        st->brake[0] = icf(w, e, 4001);
        st->brake[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1] < 0.0F && from_init ? 0.0F : s[1]);
        x->ra_int[2] = 2;
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0] * k, 0.0F);
        if (from_init) {
            st->accel[0] = st->accel[1] = 0.0F;
            st->brake[0] = icf(w, e, 4001);
            st->brake[1] = 0.0F;
        } else {
            off(x, BRAWL_KE_GRAVITY);
        }
        st->stable[0] = st->stable[1] = 0.0F;
        x->ra_int[2] = 0;
    }
}

// ref: ftMarthStatusUniqProcessSpecialNStart::initStatus (0x80A584E0): the speed x IC 4000 kept; the control and
// motion energies off
static void breaker_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    breaker_energies(w, e, icf(w, e, 4000), true);
    off(x, BRAWL_KE_CONTROL);
    off(x, BRAWL_KE_MOTION);
}

// ref: ftMarthStatusUniqProcessSpecialNStart::execStatus (0x80A5883C): a change of situation resets them from the
// summed speed (RA-Basic 2 holds the situation they were made for)
static void breaker_exec(World *w, Entity *e)
{
    if (sit_kind(e) != brawl_ext(e)->ra_int[2]) breaker_energies(w, e, 1.0F, false);
}

// ref: ftMarthStatusUniqProcessSpecialNEnd::execFixPos (0x80A58C50): every attack part's power is IC 24001 + (RA-Basic
// 0 / 30, the charge's whole seconds) x IC 24002
static void breaker_end_fixpos(World *w, Entity *e)
{
    s32 frames = brawl_ext(e)->ra_int[0];
    set_power(e, (f32)(ici(w, e, 24001) + (frames / 30) * ici(w, e, 24002)));
}

// --- Dancing Blade (ftMarthStatusUniqProcessSpecialS) -----------------------------------------------------------

// Each hit's energies for its situation: on the ground the motion energy (mode 3: its root motion), the others off;
// in the air the stop energy (mode 6) from the summed speed's x (x IC 4002 on the first hit) and gravity from its y
// (the first hit: IC 4004 when rising, else from rest), the control energy off. RA-Basic 3 holds the situation.
static void dancing_energies(World *w, Entity *e, s32 status, bool from_init)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    bool first = status == MARTH_SPECIAL_S1;
    if (air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, first && from_init ? s[0] * icf(w, e, 4002) : s[0], 0.0F);
        f32 vy = s[1];
        if (first && from_init) vy = s[1] < 0.0F ? 0.0F : icf(w, e, 4004);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy);
        if (status == MARTH_SPECIAL_S1 || status == MARTH_SPECIAL_S2) clear_unable(x, BRAWL_KE_CONTROL);
    } else {
        if (status != MARTH_SPECIAL_S2) brawl_ke_reset(w, e, BRAWL_KE_MOTION, 3, 0.0F, 0.0F);
        clear_unable(x, BRAWL_KE_STOP);
        clear_unable(x, BRAWL_KE_GRAVITY);
        if (status == MARTH_SPECIAL_S1 || status == MARTH_SPECIAL_S2) clear_unable(x, BRAWL_KE_CONTROL);
    }
    x->ra_int[3] = sit_kind(e);
}

// ref: ftMarthStatusUniqProcessSpecialS::initStatus (m106 0x810E5888): the motion energy off first, the control
// energy off last
static void dancing_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    off(x, BRAWL_KE_MOTION);
    dancing_energies(w, e, status, true);
    off(x, BRAWL_KE_CONTROL);
}

// ref: ftMarthStatusUniqProcessSpecialS::execStatus (m106 0x810E6018): reset on a change of situation
static void dancing_exec(World *w, Entity *e, s32 status)
{
    if (sit_kind(e) != brawl_ext(e)->ra_int[3]) dancing_energies(w, e, status, false);
}

// --- Dolphin Slash (ftMarthStatusUniqProcessSpecialHi) ----------------------------------------------------------

// ref: ftMarthStatusUniqProcessSpecialHi::initStatus (m106 0x810E674C): in the air the stop energy (mode 6) from
// the speed's x x IC 4012, gravity from rest, the motion energy in mode 5 (its root motion turned by an angle), the
// control energy off; on the ground the motion energy in mode 3, the rest off
static void dolphin_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e)) {
        f32 s[2];
        sum_speed(x, s);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] * icf(w, e, 4012), 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 5, 0.0F, 0.0F);
        clear_unable(x, BRAWL_KE_CONTROL);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 3, 0.0F, 0.0F);
        clear_unable(x, BRAWL_KE_STOP);
        clear_unable(x, BRAWL_KE_GRAVITY);
        clear_unable(x, BRAWL_KE_CONTROL);
    }
}

// ref: ftMarthStatusUniqProcessSpecialHi::execStatus (m106 0x810E6A5C)
static void dolphin_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *mo = &x->en[BRAWL_KE_MOTION];
    // the tilt: |stick x| past IC 4010 turns the rise by up to IC 4011 degrees against the stick, the largest
    // kept (RA-Float 4); not after the facing changed (RA-Bit 22: onChangeLr)
    f32 sx = x->pad.stick[0], ax = sm_absf(sx);
    if (!ra_bit(x, 22) && ax > icf(w, e, 4010)) {
        f32 t = icf(w, e, 4010);
        f32 deg = (ax - t) / (1.0F - t) * icf(w, e, 4011);
        f32 a = sx > 0.0F ? -(0.017453292F * deg) : 0.017453292F * deg;
        if (sm_absf(a) > sm_absf(x->ra_float[4])) x->ra_float[4] = a;
    }
    f32 s[2];
    sum_speed(x, s);
    if (ra_bit(x, 16)) {   // (the script's: the rise has begun)
        if (!ra_bit(x, 19)) {
            if (x->motion == 0x1E9) mo->stable[1] = icf(w, e, 4013);   // SpecialAirHi's x scale
            if (ra_bit(x, 20) && s[1] < 0.0F) ra_set(x, 19, true);
        } else {
            // falling: gravity from the speed's y at -IC 4014 to IC 4015, control (mode 11) at the fall's multipliers,
            // the motion energy off
            if (!((x->en_on >> BRAWL_KE_GRAVITY) & 1)) {
                brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
                x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4014);
                x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4015);
            }
            if (!((x->en_on >> BRAWL_KE_CONTROL) & 1)) {   // (mulXAccelMul / mulXSpeedMax by IC 4007, from the asm)
                brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, s[0], 0.0F);
                brawl_control_mul_x(e, icf(w, e, 4007), icf(w, e, 4007));
            }
            off(x, BRAWL_KE_MOTION);
        }
        ra_set(x, 20, true);
    }
    if (ra_bit(x, 21)) {   // the script's kinetic type 18 took over: the motion energy's angle from RA-Float 4
        mo->stable[0] = x->ra_float[4];
        ra_set(x, 21, false);
    }
}

// ref: ftMarthStatusUniqProcessSpecialHi::exitStatus (m106 0x810E6FB4)
static void dolphin_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->la_float[0] = icf(w, e, 4008);
    x->la_float[1] = icf(w, e, 4007);
    la_on(x, 3);
}

// --- Counter (ftMarthStatusUniqProcessSpecialLw) ----------------------------------------------------------------

// ref: ftMarthStatusUniqProcessSpecialLw::initStatus / execStatus (m106 0x810E7164 / 0x810E7518): in the air the stop
// energy (mode 6) from the speed's x (x IC 4016 at the start) with its limit IC 4017, gravity from the speed's y
// (rest at the start) at -IC 4018 to IC 4019, the control energy off; RA-Basic 0 holds the situation
static void counter_energies(World *w, Entity *e, bool from_init)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e)) {
        f32 s[2];
        sum_speed(x, s);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, from_init ? s[0] * icf(w, e, 4016) : s[0], 0.0F);
        x->en[BRAWL_KE_STOP].limit[0] = icf(w, e, 4017);   // (m106:c390: the energy's limit (IC 4017, 0))
        x->en[BRAWL_KE_STOP].limit[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, from_init ? 0.0F : s[1]);
        x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4018);
        x->en[BRAWL_KE_GRAVITY].stable[1] = icf(w, e, 4019);
        clear_unable(x, BRAWL_KE_CONTROL);
        x->ra_int[0] = 2;
    } else {
        x->ra_int[0] = 0;
    }
}

// ref: ftMarthStatusUniqProcessSpecialLw::execFixPos (m106 0x810E77EC): the counter part is up while the script's
// RA-Bit 17 is (RA-Bit 18 says it's up); exitStatus drops it
static void counter_fixpos(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 18)) {
        if (ra_bit(x, 17)) x->counter = 1, ra_set(x, 18, true);
    } else if (!ra_bit(x, 17)) {
        x->counter = 0;
        ra_set(x, 18, false);
    }
}

// A contact on the counter part (Marth's transactor, ft_marth.rel: the probe's 'shield' event): both fighters stop
// IC 24003 frames (16) and Marth goes to SpecialLwHit with the contact's power; its init (ref: SpecialLw::initStatus
// 0x11D branch) makes that x IC 4020 within IC 4022..4023 (IC 4021 / 4024 under g_ftManager +0x68: not read here),
// and its fix position powers every attack part with it. Claim brawl.marth.counter.
static void marth_countered(World *w, Entity *e, Entity *atk, f32 damage)
{
    BrawlExt *x = brawl_ext(e);
    s32 stop = ici(w, e, 24003);
    x->counter = 0;
    x->counter_dmg = damage;
    brawl_change_status(w, e, MARTH_SPECIAL_LW_HIT);
    brawl_psa_run_fresh(w, e);
    if (e->fighter.hitlag < stop) e->fighter.hitlag = stop;
    if (atk->fighter.hitlag < stop) atk->fighter.hitlag = stop;
}

// --- dispatch ---------------------------------------------------------------------------------------------------

static bool is_dancing(s32 st) { return st == MARTH_SPECIAL_S1 || (st >= MARTH_SPECIAL_S2 && st <= MARTH_SPECIAL_S4); }

static bool marth_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == MARTH_SPECIAL_N_START) breaker_init(w, e);
    else if (status == MARTH_SPECIAL_N_LOOP) x->ra_int[1] = ici(w, e, 24000) * 30;   // ref: ...SpecialNLoop::initStatus
    else if (is_dancing(status)) dancing_init(w, e, status);
    else if (status == MARTH_SPECIAL_HI) dolphin_init(w, e);
    else if (status == MARTH_SPECIAL_LW) counter_energies(w, e, true);
    else if (status == MARTH_SPECIAL_LW_HIT) {
        f32 p = x->counter_dmg * icf(w, e, 4020);
        if (p < icf(w, e, 4022)) p = icf(w, e, 4022);
        if (p > icf(w, e, 4023)) p = icf(w, e, 4023);
        x->ra_float[4] = p;
    } else return false;
    return true;
}

static bool marth_exec(World *w, Entity *e, s32 status)
{
    if (status == MARTH_SPECIAL_N_START) breaker_exec(w, e);
    else if (is_dancing(status)) dancing_exec(w, e, status);
    else if (status == MARTH_SPECIAL_HI) dolphin_exec(w, e);
    else if (status == MARTH_SPECIAL_LW) {
        if (sit_kind(e) != brawl_ext(e)->ra_int[0]) counter_energies(w, e, false);
    } else return false;
    return true;
}

static bool marth_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (status == MARTH_SPECIAL_LW) {   // ref: SpecialLw::exitStatus (m106 0x810E7A04)
        brawl_ext(e)->counter = 0;
        return true;
    }
    if (status != MARTH_SPECIAL_HI) return false;
    dolphin_exit(w, e);
    return true;
}

static bool marth_fixpos(World *w, Entity *e, s32 status)
{
    if (status == MARTH_SPECIAL_LW) {
        counter_fixpos(e);
        return true;
    }
    if (status == MARTH_SPECIAL_LW_HIT) {   // every attack part at the countered power (SpecialLw::execFixPos)
        if (brawl_ext(e)->ra_float[4] > 0.0F) set_power(e, (f32)(s32)brawl_ext(e)->ra_float[4]);
        return true;
    }
    if (status != MARTH_SPECIAL_N_END) return false;   // (0x119, the full charge's end, has its own hitboxes)
    breaker_end_fixpos(w, e);
    return true;
}

// ref: ftMarthStatusUniqProcessSpecialHi::onChangeLr (m106 0x810E7058): a turn drops the tilt
static void marth_lr_changed(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status != MARTH_SPECIAL_HI) return;
    brawl_ext(e)->ra_float[4] = 0.0F;
    ra_set(brawl_ext(e), 22, true);
}

// The attack log of Marth's statuses (getFtStatusData(0x11, status), read from the foxmarth dump's table at
// 0x80B87FD0: log kind 2 for all): Shield Breaker 19 (0x112 forces, the loop and ends go on), Dancing Blade 58 (each
// hit forces a new attack), Dolphin Slash 59, Counter 60 (0x115 forces, the hit goes on); Final 61. Claim
// brawl.hit.log-id.
static bool marth_log(s32 status, u8 *id, bool *force)
{
    static const u8 kId[] = { 19, 58, 59, 60, 61, 19, 19, 19, 58, 58, 58, 60 };   // 0x112..0x11D
    static const u8 kForce[] = { 1, 1, 0, 1, 1, 0, 0, 0, 1, 1, 1, 0 };
    if (status < 0x112 || status > 0x11D) return false;
    *id = kId[status - 0x112];
    *force = kForce[status - 0x112];
    return true;
}

// The counter part's sphere (paramMarthSpecialLwShield, IC 4025..4028: TopN-relative offset, laid out as Ike's
// 4030..4033, and size: (0, 9.3, 0), 9.2): the sphere a hitbox must touch, a weapon's as a fighter's (claim brawl.marth.counter-sphere;
// the xreflect matrix's projectiles met it 3 .. 5 ticks before they reached his hurt capsules)
static bool marth_counter_sphere(World *w, const Entity *e, Vec3 *c, f32 *r)
{
    Entity *m = (Entity *)e;   // (the parameter reads take a mutable fighter; they don't change it)
    f32 lr = (f32)e->posture.facing;
    *c = v3(e->posture.pos.x + icf(w, m, 4027) * lr, e->posture.pos.y + icf(w, m, 4026), e->posture.pos.z - icf(w, m, 4025) * lr);
    *r = icf(w, m, 4028);
    return true;
}

const BrawlUniq kBrawlUniqMarth = { .kind = 0x11, .init = marth_init, .exec = marth_exec, .exit = marth_exit,
                                    .fixpos = marth_fixpos, .lr_changed = marth_lr_changed, .log = marth_log,
                                    .countered = marth_countered, .counter_sphere = marth_counter_sphere };
