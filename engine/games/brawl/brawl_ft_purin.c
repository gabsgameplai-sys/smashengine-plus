// brawl_ft_purin.c — Jigglypuff's specials (brawl_uniq.h): Rollout (0x112 start, 0x117 / 0x118 charge, 0x119 / 0x11A roll on the ground / in
// the air, 0x11B turn, 0x11C / 0x11D end), Pound (0x113), Sing (0x114), Rest (0x115: its scripts alone), Puff Up (0x116, 0x11E, 0x11F: not
// ported). Her classes are ft_purin.rel's (module 124 in our dumps, unnamed: ftPurinStatusUniqProcess*) read with tools/brawl_lift.py
// (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_purin_*). Constants: brawl_article.c kPurinParams.
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_kirby_copy.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "sm_hit.h"

enum {
    PU_N_START = 0x112, PU_S = 0x113, PU_HI = 0x114, PU_LW = 0x115, PU_FINAL = 0x116, PU_N_HOLD = 0x117, PU_N_HOLD_MAX = 0x118,
    PU_N_ROLL = 0x119, PU_N_ROLL_AIR = 0x11A, PU_N_TURN = 0x11B, PU_N_END = 0x11C, PU_N_HIT_END = 0x11D,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static s32 sit_kind(const Entity *e) { return air(e) ? 2 : 0; }   // Situation.getKind: 0 ground, 2 air
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }

// soKineticUtility::clearUnableEnergy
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
        if (((x->en_on >> i) & 1) && i != BRAWL_KE_GROUND_MOVEMENT && i != BRAWL_KE_JOSTLE) {   // (getSumSpeed(&{1}): claim brawl.ke.sum-speed)
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// --- Pound (ftPurinStatusUniqProcessSpecialS, 0x113) -------------------------------------------------------------------------

// ref: m124:b860 (0x8109F48C): the stick's y past IC 4038 (to IC 4039) maps to an angle up to IC 4040 degrees, in radians
static f32 pound_angle(World *w, Entity *e)
{
    f32 sy = brawl_ext(e)->pad.stick[1], a = sm_absf(sy);
    if (a > icf(w, e, 4039)) a = icf(w, e, 4039);
    a -= icf(w, e, 4038);
    if (a < 0.0F) a = 0.0F;
    if (sy < 0.0F) a = -a;
    return a * icf(w, e, 4040) / (icf(w, e, 4039) - icf(w, e, 4038)) * 0.017453292F;
}

// ref: ftPurinStatusUniqProcessSpecialS::execStatus (m124 0x8109F094): in the air, once the script raises RA-Bit 17 the punch flies along
// the stick's angle at IC 4043 (the stop energy's x times the facing, the gravity energy's speed the sin); while RA-Basic 0 is 1
// (the punch's active frames) every frame takes IC 4044 off the summed speed (RA-Bit 18, the first of them, resets the stop energy to
// mode 22 and the gravity's accel and brake: the punch no longer falls)
static void pound_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) return;
    if (ra_bit(x, 17)) {
        ra_set(x, 17, false);
        f32 sn, cs;
        brawl_sincos_rad(pound_angle(w, e), &sn, &cs);
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        st->speed[0] = (f32)e->posture.facing * (cs * icf(w, e, 4043));
        st->speed[1] = 0.0F;
        x->en[BRAWL_KE_GRAVITY].speed[1] = sn * icf(w, e, 4043);
    }
    if (x->ra_int[0] == 1) {
        f32 s[2];
        sum_speed(x, s);
        f32 e1 = s[1] * icf(w, e, 4044), e2 = s[0] * icf(w, e, 4044);
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        if (ra_bit(x, 18)) {
            brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, e2, 0.0F);
            g->accel[1] = 0.0F;   // (the gravity energy's raw +0x10 / +0x18: its accel and brake)
            g->brake[1] = 0.0F;
            g->speed[1] = e1;
            ra_set(x, 18, false);
        } else {
            x->en[BRAWL_KE_STOP].speed[0] = e2;
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
            g->speed[1] = e1;
        }
    }
    if (ra_bit(x, 18)) ra_set(x, 18, false);
}

// --- Rollout (ftPurinStatusUniqProcessSpecialN*, m124) ----------------------------------------------------------------------
//
// The work variables: RA-Float 5 the charge (the roll's speed and spin), 6 the ball's spin angle, 7 the last ground speed, 8 the ground
// brake, 9 the turn the stick asks (0 none), 10 the way it rolls (its lr), 16 the turn's last speed, 17 the lr the start's reversal window
// settles on; RA-Basic 0 the roll's frames left (IC 24000), 2 the squash counter, 8 the situation, 13 the reversal window; RA-Bit 16 the
// charge is full, 20 reversed in the window, 21 the roll is over, 22 landed. Claim brawl.purin.rollout.

#define TWO_PI 6.2831855F
#define HALF_PI 1.5707964F
#define THREE_HALF_PI 4.712389F
#define PI_F 3.1415927F

static f32 wrap(f32 v)
{
    while (v < 0.0F) v += TWO_PI;
    while (v > TWO_PI) v -= TWO_PI;
    return v;
}

static void request(BrawlExt *x, s32 st) { x->pending_status = st; }

// Attack.clearAll
static void attack_clear_all(Entity *e)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) e->hit.hb[i].state = SM_HB_OFF;
    brawl_ext(e)->purin_hb_saved = 0;
}

static void set_lr(Entity *e, f32 lr) { e->posture.facing = lr < 0.0F ? -1 : 1; }

// the stop energy reset and its fields zeroed with no limit (the roll's, the turn's: resetEnergy then +0x10..+0x2c written)
static void stop_plain(World *w, Entity *e, s32 mode, f32 sx)
{
    BrawlEnergy *st = &brawl_ext(e)->en[BRAWL_KE_STOP];
    brawl_ke_reset(w, e, BRAWL_KE_STOP, mode, sx, 0.0F);
    st->accel[0] = st->accel[1] = st->stable[0] = st->stable[1] = st->brake[0] = st->brake[1] = 0.0F;
    st->limit[0] = st->limit[1] = -1.0F;
}

// the gravity energy of the air statuses: mode 0 at the vertical speed, falling IC 4000 a frame to at most IC 4001
static void air_gravity(World *w, Entity *e, f32 sy)
{
    BrawlEnergy *g = &brawl_ext(e)->en[BRAWL_KE_GRAVITY];
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sy);
    g->accel[1] = -icf(w, e, 4000);
    g->stable[1] = icf(w, e, 4001);
    g->limit[1] = icf(w, e, 4001);
}

// ref: SpecialNStart / SpecialNHold / SpecialNHoldMax::initStatus and their change of situation (m124 0x80AC92C8 ...): on the floor the
// stop energy (mode 22) holds 0.0001 x the lr, braking nothing; in the air it takes the summed x (mode 6) and gravity the summed y
static void start_energies(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (!air(e)) {
        f32 k = 0.0001F * x->ra_float[17];
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, k, 0.0F);
        x->en[BRAWL_KE_STOP].stable[0] = k;
        x->en[BRAWL_KE_STOP].stable[1] = 0.0F;
        x->ra_float[8] = icf(w, e, 4002);
        clear_unable(x, BRAWL_KE_GRAVITY);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0], 0.0F);
        air_gravity(w, e, s[1]);
    }
}

// ref: ftPurinStatusUniqProcessSpecialNUtil::ftPurinSpecialNInit (0x80AD1FA0)
static void n_init_vars(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_float[12] = x->ra_float[13] = x->ra_float[14] = 1.0F;   // (the model's scale)
    x->ra_int[0] = brawl_ic_basic_i(w, e, 24000);
    x->ra_int[1] = -1;
    x->ra_int[2] = -1;
    x->ra_int[3] = 0;
    x->ra_float[6] = 0.0F;
    x->ra_float[11] = 0.0F;
    x->ra_float[9] = 0.0F;
    x->ra_int[4] = 0;
    x->ra_int[5] = 0;
    x->ra_float[5] = icf(w, e, 4023);
    ra_set(x, 16, false);
}

// ref: SpecialNStart::checkStartTurn (0x80AC9A20): the B-reversal window (IC 23043 frames): on its last frame the stick past IC 3184 to a side
// (else the lr kept) that isn't the facing sets RA-Bit 20 and the lr RA-Float 17 for the charge to turn to
static void check_start_turn(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t = x->ra_int[13];
    if (t > 0) {
        if (t - 1 <= 0) {
            f32 sx = x->pad.stick[0], f30;
            if (sx > icf(w, e, 3184)) {
                f30 = 1.0F;
            } else {
                f30 = x->ra_float[17];
                if (sx < -icf(w, e, 3184)) f30 = -1.0F;
            }
            if (f30 != (f32)e->posture.facing) {
                ra_set(x, 20, true);
                x->ra_float[17] = f30;
            }
        }
        x->ra_int[13] = t - 1;
    }
}

// the charge's spin: the ball turns RA-Float 5 x IC 4026 degrees a frame (IC 4026 x its lr)
static void spin_charge(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_float[6] = wrap(x->ra_float[6] + x->ra_float[5] * (0.017453292F * icf(w, e, 4026)) * x->ra_float[10]);
}

static s32 squash_count(BrawlExt *x)
{
    s32 t = x->ra_int[2];
    if (t >= 0 && t <= 3) x->ra_int[2]++;   // (the model's scale table)
    return t;
}

// Model.setNodeRotate(node 4, {spin, 180 if facing left else 0, as posed}) (`spin` false: the y only) and Model.setNodeScale(node 3, {1, y, z}) with
// the squash table (RA-Basic 2 in 0..3: y .65 .7 .8 1, z 1.1 1.35 1.3 1.2; claim brawl.purin.rollout-nodes); a status change drops them, so
// each status that sets them does it from its init, execStatus and execStop
// Her XRotN (3) and YRotN (4) in the skeleton of the fighter running this code: Kirby's copy has them at 6 and 7 (the copy's node convert data;
// before this the roll turned his EyeYellowM and EyeYellowBigM: the copy rolled without turning and lost its eyes, PB-B-KIRBY-COPY2)
static s32 pnode(const Entity *e, s32 n) { return brawl_kirby_copy(e) ? n + 3 : n; }

static void nodes_set(Entity *e, bool spin, bool scale, s32 squash)
{
    BrawlExt *x = brawl_ext(e);
    static const f32 kY[4] = { 0.65F, 0.7F, 0.8F, 1.0F }, kZ[4] = { 1.1F, 1.35F, 1.3F, 1.2F }, zero[3] = { 0.0F, 0.0F, 0.0F };
    f32 one[3] = { 1.0F, 1.0F, 1.0F };
    f32 r[3] = { spin ? 57.29578F * x->ra_float[6] : 0.0F, e->posture.facing < 0 ? 180.0F : 0.0F, 0.0F };
    if (spin) x->purin_spin = r[0];
    brawl_node_override_ex(e, 0, pnode(e, 4), (u8)((spin ? BRAWL_NOV_RX : 0) | BRAWL_NOV_RY), r, one);
    if (scale) {
        f32 sc[3] = { 1.0F, 1.0F, 1.0F };
        if (squash >= 0 && squash <= 3) sc[1] = kY[squash], sc[2] = kZ[squash];
        brawl_node_override_ex(e, 1, pnode(e, 3), 0, zero, sc);
    }
}

static void n_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 lr = (f32)e->posture.facing;
    x->ra_float[10] = lr;
    x->ra_int[13] = brawl_ic_basic_i(w, e, 23043);
    x->ra_float[17] = lr;
    n_init_vars(w, e);
    start_energies(w, e);
    x->ra_int[8] = sit_kind(e);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

static void n_start_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = sit_kind(e);
    x->ra_float[9] = 0.0F;
    check_start_turn(w, e);
    if (t1 != x->ra_int[8]) start_energies(w, e);
    x->ra_int[8] = t1;
}

static void fx_blink(World *w, Entity *e, bool on);

// ref: SpecialNHold::initStatus (0x80AC9BB8)
static void n_hold_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == PU_N_HOLD && ra_bit(x, 20)) {
        set_lr(e, x->ra_float[17]);
        x->ra_float[10] = x->ra_float[17];
    }
    start_energies(w, e);
    x->ra_int[8] = sit_kind(e);
    nodes_set(e, status == PU_N_HOLD_MAX, false, -1);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
    if (status == PU_N_HOLD_MAX) {
        x->ra_int[10] = x->ra_int[11] = x->ra_int[12] = 0;
        fx_blink(w, e, true);   // ref: SpecialNHoldMax::initStatus (0x80ACB2A0): reqCommon 35
    }
}

// ref: SpecialNHold::execStatus (0x80ACA0E4): the charge grows IC 4025 a frame to IC 4024, where RA-Bit 16 goes up and the hold is the full one
static void n_hold_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = sit_kind(e);
    x->ra_float[9] = 0.0F;
    x->ra_float[5] += icf(w, e, 4025);
    if (x->ra_float[5] >= icf(w, e, 4024)) {
        x->ra_float[5] = icf(w, e, 4024);
        ra_set(x, 16, true);
        request(x, PU_N_HOLD_MAX);
    }
    spin_charge(w, e);
    nodes_set(e, true, false, -1);
    if (t1 != x->ra_int[8]) start_energies(w, e);
    x->ra_int[8] = t1;
}

static void n_hold_max_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = sit_kind(e);
    x->ra_float[9] = 0.0F;
    spin_charge(w, e);
    nodes_set(e, true, false, -1);
    if (t1 != x->ra_int[8]) start_energies(w, e);
    x->ra_int[8] = t1;
}


// Presentation of the Rollout (cosmetic events only, nothing here is read back by the sim). The game's scripts-in-code: HoldMax / Roll / RollAir
// execFixPosCounter. A world dust (ef_common 10) is placed at x + 5 * randf() on the floor, turned by the floor's slope; the draw is a hash of
// the tick, not the sim's RNG. Claim brawl.fx.purin-roll.
static f32 fx_rand(World *w, s32 salt) { return (f32)(((u32)w->tick * 2654435761u + (u32)salt * 40503u) >> 16 & 0xFFFFu) * (1.0F / 65536.0F); }

static void fx_dust(World *w, Entity *e, bool at_pos_x_only, f32 yaw_sign)
{
    BrawlExt *x = brawl_ext(e);
    (void)x;
    Vec3 p = e->posture.pos;
    f32 slope = 0.0F;
    if (!air(e)) slope = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(-e->coll.floor_normal.x, e->coll.floor_normal.y)) * 57.29578F;
    if (!at_pos_x_only) p.x += 5.0F * fx_rand(w, 0);
    brawl_gfx_world(w, e, 10u, p, v3(0.0F, yaw_sign * 90.0F * (f32)e->posture.facing, slope), 1.0F);
}

static void fx_follow(World *w, Entity *e, u32 id, s32 bone)
{
    f32 f[10] = { 0 };
    s32 iv[10] = { 0 };
    iv[0] = (s32)id, iv[1] = bone, f[8] = 1.0F;
    brawl_gfx_event(w, e, 0x11010000u, f, iv, 10);
}

static void fx_blink(World *w, Entity *e, bool on)
{
    BrawlExt *x = brawl_ext(e);
    if (on && !ra_bit(x, 19)) {
        brawl_gfx_common_flash(w, e, 35);
        ra_set(x, 19, true);
    } else if (!on && ra_bit(x, 19)) {
        brawl_gfx_common_remove(w, e, 35);
        ra_set(x, 19, false);
    }
}

// ref: SpecialNHoldMax::execFixPosCounter (0x80ACB420): dust every 10 frames and the roll's smoke on node 6
static void hold_max_fx(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (++x->ra_int[10] >= 10) {
        fx_dust(w, e, false, 1.0F);
        x->ra_int[10] = 0;
    }
    if (++x->ra_int[11] >= 10) {
        fx_follow(w, e, 0x260002u, 6);
        x->ra_int[11] = 0;
    }
}

// ref: SpecialNRoll::execFixPosCounter (0x80ACCB00) / SpecialNRollAir::execFixPosCounter (0x80ACE6BC), the effects half: at IC 4034 of speed or
// more, dust (floor only on the ground; the air roll draws it too) every 4 frames, smoke every 8, a spark every 4 and the body blink
static void roll_fx(World *w, Entity *e, bool in_air)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (sm_absf(s[0]) >= icf(w, e, 4034)) {
        if (in_air || !air(e)) {
            if (++x->ra_int[10] >= 4) {
                fx_dust(w, e, false, 1.0F);
                x->ra_int[10] = 0;
            }
        }
        if (++x->ra_int[11] >= 8) {
            fx_follow(w, e, 0x260002u, 6);
            x->ra_int[11] = 0;
        }
        if (++x->ra_int[12] >= 4) {
            fx_follow(w, e, 29u, 6);   // (the game: world spark at node 6's position, turned to her side)
            x->ra_int[12] = 0;
        }
        fx_blink(w, e, true);
    } else {
        x->ra_int[10] = x->ra_int[11] = x->ra_int[12] = 0;
        fx_blink(w, e, false);
    }
}

// the roll's energies on the floor (a change of situation or the turn's end): the stop energy takes the summed x with nothing braking it, the
// floor friction considered, gravity off
static void roll_ground_energies(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    stop_plain(w, e, 0, s[0]);
    clear_unable(x, BRAWL_KE_GRAVITY);
}

// ref: SpecialNRoll::setKineticRollAir (0x80ACD6E8)
static void roll_air_energies(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    stop_plain(w, e, 6, s[0]);
    air_gravity(w, e, s[1]);
}

// ref: SpecialNRoll::initStatus (0x80ACB970)
static void n_roll_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    s32 prev = x->prev_status;
    if (prev == PU_N_TURN) {
        if (x->ra_float[9] != 0.0F) {
            x->ra_float[10] = x->ra_float[9];
            set_lr(e, x->ra_float[9]);
            x->ra_float[9] = 0.0F;
            x->ra_int[3] = 0;
        }
        stop_plain(w, e, 0, s[0]);
        clear_unable(x, BRAWL_KE_GRAVITY);
        brawl_pow_mul_reset(w, e);   // (ftLogTransactor::resetLogActionInfo(19, 1): a new attack for the staleness)
    } else {
        f32 f31;
        if (prev == PU_N_ROLL_AIR) {
            x->ra_float[8] = icf(w, e, 4002);
            f31 = x->ra_float[7] * x->ra_float[10];
        } else {
            f31 = x->ra_float[10] * (icf(w, e, 4031) * (x->ra_float[5] - icf(w, e, 4029)));
        }
        stop_plain(w, e, 0, f31);
        clear_unable(x, BRAWL_KE_GRAVITY);
    }
    nodes_set(e, true, false, -1);   // (the node's rotation x is the last status's spin: getNodeRotate)
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

static void n_roll_air_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    roll_air_energies(w, e);
    nodes_set(e, true, false, -1);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

// ref: SpecialNRoll::execStatus (0x80ACBF4C) and SpecialNRollAir::execStatus (0x80ACD9E8; `in_air`): the ball turns (RA-Float 6), the roll's
// frames count down (RA-Basic 0) and end where the ball's spin passes the half turn, the stick past IC 4011 against the way it rolls turns it
// (RA-Float 9 holds the new way; Attack.clearAll, SpecialNTurn), the speed follows the charge (RA-Float 5, falling IC 4028 a frame, over at
// IC 4029): on the floor it is the charge's speed along the floor (the slope adds IC 4033 of it), at most IC 4004 / 4005; in the air it is
// the charge's speed less IC 4007, at least IC 4008
static void n_roll_exec(World *w, Entity *e, bool in_air)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = sit_kind(e), t2 = x->ra_int[8];
    x->ra_float[9] = 0.0F;
    s32 sq = squash_count(x);
    f32 t8 = x->ra_float[6];
    f32 e1 = 0.2F * icf(w, e, 4022) * x->ra_float[10], f29;
    if (t1 == 0) {
        f29 = e1 * (0.017453292F * x->ra_float[5]);
    } else {
        f32 e2 = 0.017453292F * x->ra_float[5] * icf(w, e, 4030);
        f29 = e1 * e2;
    }
    f32 f31 = wrap(t8 + f29);
    x->ra_float[6] = f31;
    x->ra_int[0] -= 1;
    if (x->ra_int[0] <= 0 && f31 > HALF_PI && f31 < THREE_HALF_PI) {
        bool half = f29 > 0.0F ? (f31 > PI_F && t8 < PI_F) : (f31 < PI_F && t8 > PI_F);
        if (half) {
            x->ra_int[0] = 0;
            if (in_air) {
                attack_clear_all(e);
                request(x, PU_N_END);
            } else {
                ra_set(x, 21, true);
            }
        }
    }
    f32 sx = x->pad.stick[0];
    if (sm_absf(sx) > icf(w, e, 4011)) {
        f32 f30 = sx > 0.0F ? 1.0F : -1.0F;
        if (f30 != x->ra_float[10]) {
            attack_clear_all(e);
            x->ra_float[9] = f30;
            x->ra_float[10] = -f30;
            request(x, PU_N_TURN);
        }
    }
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    if (t1 == 0) {
        if (t1 != t2) roll_ground_energies(w, e);
        f32 e3 = x->ra_float[10] * (icf(w, e, 4031) * (x->ra_float[5] - icf(w, e, 4029)));
        f32 nx = e->coll.floor_normal.x;
        f32 e4 = sm_absf(nx * e3) * icf(w, e, 4033);
        f32 v = nx > 0.0F ? e3 + e4 : e3 - e4;
        f32 lim = icf(w, e, 4004);
        if (sm_absf(v) > lim) v = v < 0.0F ? -lim : lim;
        lim = icf(w, e, 4005);
        if (sm_absf(v) > lim) v = v < 0.0F ? -lim : lim;
        x->ra_float[7] = sm_absf(v);
        st->speed[0] = v;
        st->speed[1] = 0.0F;
    } else {
        if (t1 != t2) roll_air_energies(w, e);
        f32 e5 = x->ra_float[10] * (icf(w, e, 4031) * (x->ra_float[5] - icf(w, e, 4029)));
        f32 f1 = e5 > 0.0F ? icf(w, e, 4007) : -icf(w, e, 4007);
        f32 v = e5 - f1;
        if (sm_absf(v) < icf(w, e, 4008)) v = (v < 0.0F ? -1.0F : 1.0F) * icf(w, e, 4008);
        st->speed[0] = v;
        st->speed[1] = 0.0F;
        x->ra_float[7] = sm_absf(v);
    }
    x->ra_float[5] -= icf(w, e, 4028);
    if (x->ra_float[5] < icf(w, e, 4029)) {
        if (in_air) {
            attack_clear_all(e);
            request(x, PU_N_END);
        } else {
            ra_set(x, 21, true);
        }
    }
    nodes_set(e, true, true, sq);
    x->ra_int[8] = t1;
}

// ref: ftSetPowerPurinSpecialN (0x80AD1E0C): the first attack part is out only at IC 4034 of speed or more (off, it is kept for when it
// returns, with its record of who it hit cleared), and then its power is (|speed| + IC 4016) x IC 4017, at least 1
static void set_power_n(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    Hitbox *hb = &e->hit.hb[0];
    if (sm_absf(s[0]) < icf(w, e, 4034)) {
        if (hb->state != SM_HB_OFF) {
            x->purin_hb = *hb;
            x->purin_hb_saved = 1;
            hb->state = SM_HB_OFF;
        }
        return;
    }
    if (hb->state == SM_HB_OFF && x->purin_hb_saved) {
        *hb = x->purin_hb;
        for (int i = 0; i < SM_HIT_RECORDS; i++) {
            hb->rec[i].victim = -1;
            hb->rec[i].flags = 0;
            hb->rec[i].rehit = 0;
        }
        hb->state = SM_HB_NEW;
        x->purin_hb_saved = 0;
    }
    if (hb->state != SM_HB_OFF) {
        s32 p = (s32)((sm_absf(s[0]) + icf(w, e, 4016)) * icf(w, e, 4017));
        hb->damage = (f32)(p < 1 ? 1 : p);
    }
}

// ref: SpecialNRoll::execFixPosCounter (0x80ACCB00): the roll over (RA-Bit 21) ends it; else the power follows the speed. (The wall's bounce
// is not made: no wall is reached on the traced stages; divergence brawl.purin.rollout-wall.)
static void n_roll_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (ra_bit(x, 21)) {
        attack_clear_all(e);
        request(x, PU_N_END);
        return;
    }
    roll_fx(w, e, false);
    set_power_n(w, e);
}

// ref: SpecialNRollAir::execFixPosCounter (0x80ACE6BC) with the speed the status began the frame with (`vy` the gravity energy's): landed from the
// air (the situation is the floor's already): |vy| x IC 4014 bounces it up, below IC 4015 it rolls (RA-Bit 22); SpecialNRollAir::execFixPos
// (0x80ACF144) then goes to the ground roll
static void n_roll_air_fixpos(World *w, Entity *e, f32 vy)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) {
        f32 e4 = sm_absf(vy) * icf(w, e, 4014);
        if (e4 < icf(w, e, 4015)) {
            ra_set(x, 22, true);
        } else {
            x->en[BRAWL_KE_GRAVITY].speed[1] = e4;
            f32 sx = x->pad.stick[0];
            if (sm_absf(sx) > icf(w, e, 4011)) {
                x->ra_float[10] = sx > 0.0F ? 1.0F : -1.0F;
                x->en[BRAWL_KE_STOP].speed[0] = x->ra_float[7] * x->ra_float[10];
                x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
            }
        }
        x->ra_int[2] = 0;
    }
    roll_fx(w, e, true);
    set_power_n(w, e);
}

// ref: SpecialNRollAir::execFixPos (0x80ACF144)
static void n_roll_air_fixpos_post(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e) && ra_bit(x, 22)) {
        request(x, PU_N_ROLL);
        ra_set(x, 22, false);
        fx_dust(w, e, true, 1.0F);   // ref: SpecialNRollAir::execFixPos: dust where she lands
    }
}

// the turn's energies in the air (setKineticTurnAir 0x80AD05D8): the stop energy (mode 6) braking IC 4007 with a stable speed of IC 4008
static void turn_air_energies(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0], 0.0F);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    st->accel[0] = st->accel[1] = 0.0F;
    st->brake[0] = icf(w, e, 4007);
    st->brake[1] = 0.0F;
    st->stable[0] = icf(w, e, 4008);
    st->stable[1] = 0.0F;
    st->limit[0] = st->limit[1] = -1.0F;
    air_gravity(w, e, s[1]);
}

static void n_turn_init(World *w, Entity *e)
{
    fx_blink(w, e, false);
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    x->ra_float[4] = s[0];
    x->ra_float[8] = -0.05F * s[0];
    if (!air(e)) {
        stop_plain(w, e, 0, s[0]);
        clear_unable(x, BRAWL_KE_GRAVITY);
    } else {
        turn_air_energies(w, e);
    }
    x->ra_int[4] = 0;
    {   // (SpecialNTurn::initStatus sets no node: the roll's rotation stays for the first frame)
        static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
        f32 r[3] = { x->purin_spin, e->posture.facing < 0 ? 180.0F : 0.0F, 0.0F };
        brawl_node_override_ex(e, 0, pnode(e, 4), BRAWL_NOV_RX | BRAWL_NOV_RY, r, one);
    }
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

// ref: SpecialN::updateKineticTurnGround (0x80AD03D8): the turn brakes on the floor: the summed speed plus the floor's friction x IC 4032 x the
// brake RA-Float 8 (the slope's share IC 4033 of it)
static void turn_ground_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 fr = 1.0F;   // Ground.getDownFriction(0): the traced floor's (claim brawl.purin.rollout)
    f32 t5 = x->ra_float[8];
    f32 nx = e->coll.floor_normal.x;
    f32 e1 = t5 * sm_absf(nx) * icf(w, e, 4033);
    f32 f28;
    if (nx > 0.0F) {
        f32 e2 = fr * icf(w, e, 4032) * (t5 + e1);
        f28 = s[0] + e2;
    } else {
        f32 e3 = fr * icf(w, e, 4032) * (t5 - e1);
        f28 = s[0] + e3;
    }
    x->en[BRAWL_KE_STOP].speed[0] = f28;
    x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
    x->ra_float[16] = f28;
}

// ref: SpecialNTurn::execStatus (0x80ACF760)
static void n_turn_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = sit_kind(e), t2 = x->ra_int[8];
    s32 sq = squash_count(x);
    x->ra_float[6] = wrap(x->ra_float[6] + 0.2F * icf(w, e, 4012) * x->ra_float[10]);
    x->ra_int[0] -= 1;
    if (x->ra_int[0] <= 0) {
        x->ra_float[10] = -x->ra_float[10];
        attack_clear_all(e);
        request(x, PU_N_END);
    }
    if (t1 == 0) {
        if (t1 != t2) {
            f32 s0[2];
            sum_speed(x, s0);
            stop_plain(w, e, 0, s0[0]);
            clear_unable(x, BRAWL_KE_GRAVITY);
        }
        turn_ground_update(w, e);
        f32 s[2];
        sum_speed(x, s);
        x->correct = s[0] > icf(w, e, 4013) ? 1 : 2;
    } else if (t1 != t2) {
        turn_air_energies(w, e);
    }
    nodes_set(e, true, true, sq);
    x->ra_int[8] = t1;
}

// ref: SpecialNTurn::execFixPos (0x80ACFFE4): on the floor, once the speed has turned (RA-Float 16 against the speed it began with, RA-Float 4)
// as far as IC 4035 of it, the roll goes on the other way (SpecialNRoll)
static void n_turn_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e)) return;
    f32 t2 = x->ra_float[16], t3 = x->ra_float[4];
    bool turned = t3 > 0.0F ? (t2 < 0.0F && sm_absf(t2) >= sm_absf(t3 * icf(w, e, 4035)))
                            : (t2 > 0.0F && sm_absf(t2) >= sm_absf(t3 * icf(w, e, 4035)));
    if (turned) {
        x->ra_int[9] = 283;
        request(x, PU_N_ROLL);
    }
}

// ref: SpecialNEnd::initStatus (0x80AD0800): the speed kept IC 4020 (x) / IC 4021 (y) in the air, gravity IC 4000 to IC 4001
static void n_end_energies(World *w, Entity *e, bool init)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (!air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, init ? s[0] * icf(w, e, 4020) : s[0], 0.0F);
        clear_unable(x, BRAWL_KE_GRAVITY);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, init ? s[0] * icf(w, e, 4020) : s[0], 0.0F);
        air_gravity(w, e, init ? s[1] * icf(w, e, 4021) : s[1]);
    }
}

static void n_end_init(World *w, Entity *e)
{
    fx_blink(w, e, false);
    BrawlExt *x = brawl_ext(e);
    n_end_energies(w, e, true);
    x->nov[0].on = x->nov[1].on = 0;   // (Model.clearNodeSRT on both nodes)
    x->ra_float[9] = 0.0F;
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

static void n_end_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 t1 = sit_kind(e);
    x->ra_float[9] = 0.0F;
    s32 sq = squash_count(x);
    {
        static const f32 zero[3] = { 0.0F, 0.0F, 0.0F };
        f32 sc[3] = { 1.0F, 1.0F, 1.0F };
        static const f32 kY[4] = { 0.65F, 0.7F, 0.8F, 1.0F }, kZ[4] = { 1.1F, 1.35F, 1.3F, 1.2F };
        if (sq >= 0 && sq <= 3) sc[1] = kY[sq], sc[2] = kZ[sq];
        brawl_node_override_ex(e, 1, pnode(e, 3), 0, zero, sc);
    }
    if (t1 != x->ra_int[8]) n_end_energies(w, e, false);
    x->ra_int[8] = t1;
}

// ref: SpecialNHitEnd::initStatus (0x80AD1040): bounced off what it hit: stop (mode 6) at IC 4018 (times the speed on the floor), gravity at IC 4019 up
static void n_hit_end_init(World *w, Entity *e)
{
    fx_blink(w, e, false);
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    f32 f1 = !air(e) ? s[0] * icf(w, e, 4018) : icf(w, e, 4018);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, f1, 0.0F);
    air_gravity(w, e, icf(w, e, 4019));
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

// ref: SpecialNHitEnd::execStatus (0x80AD12B8): the ball spins on; once it falls faster than IC 4001 and the control energy is off, the control
// energy takes the summed x and the stop energy goes
static void n_hit_end_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 sq = squash_count(x);
    x->ra_float[6] = wrap(x->ra_float[6] + 0.2F * icf(w, e, 4012) * x->ra_float[10] * icf(w, e, 4030));
    f32 s[2];
    sum_speed(x, s);
    if (s[1] <= -icf(w, e, 4001) && !((x->en_on >> BRAWL_KE_CONTROL) & 1)) {
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
        clear_unable(x, BRAWL_KE_STOP);
    }
    nodes_set(e, true, true, sq);
    x->ra_int[8] = sit_kind(e);
}

// --- the table ----------------------------------------------------------------------------------------------------------------

static bool purin_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case PU_N_START: n_start_init(w, e); break;
    case PU_N_HOLD: case PU_N_HOLD_MAX: n_hold_init(w, e, status); break;
    case PU_N_ROLL: n_roll_init(w, e); break;
    case PU_N_ROLL_AIR: n_roll_air_init(w, e); break;
    case PU_N_TURN: n_turn_init(w, e); break;
    case PU_N_END: n_end_init(w, e); break;
    case PU_N_HIT_END: n_hit_end_init(w, e); break;
    default: break;
    }
    return true;
}

static bool purin_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case PU_S: pound_exec(w, e); break;
    case PU_N_START: n_start_exec(w, e); break;
    case PU_N_HOLD: n_hold_exec(w, e); break;
    case PU_N_HOLD_MAX: n_hold_max_exec(w, e); break;
    case PU_N_ROLL: n_roll_exec(w, e, false); break;
    case PU_N_ROLL_AIR:
        x->purin_vy = x->en[BRAWL_KE_GRAVITY].speed[1];   // (the vertical speed the roll landed with: read before the frame's energies)
        n_roll_exec(w, e, true);
        break;
    case PU_N_TURN: n_turn_exec(w, e); break;
    case PU_N_END: n_end_exec(w, e); break;
    case PU_N_HIT_END: n_hit_end_exec(w, e); break;
    default: break;
    }
    return true;
}

static bool purin_fixpos_pre(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case PU_N_ROLL: n_roll_fixpos(w, e); return true;
    case PU_N_ROLL_AIR: n_roll_air_fixpos(w, e, x->purin_vy); return true;
    case PU_N_HOLD_MAX: hold_max_fx(w, e); return false;
    default: return false;
    }
}

static bool purin_fixpos(World *w, Entity *e, s32 status)
{
    switch (status) {
    case PU_N_ROLL_AIR: n_roll_air_fixpos_post(w, e); return true;
    case PU_N_TURN: n_turn_fixpos(w, e); return true;
    default: return false;
    }
}

// ref: SpecialNHold::execStop (0x80ACA774) and the statuses that share it: the node rotation kept through the hitlag frames
static bool purin_exec_stop(World *w, Entity *e, s32 status)
{
    (void)w;
    switch (status) {
    case PU_N_HOLD: case PU_N_HOLD_MAX: case PU_N_ROLL: case PU_N_TURN: case PU_N_HIT_END: nodes_set(e, true, false, -1); return true;
    default: return false;
    }
}

// ref: ftPurinTransactor::notifyEventCollisionAttackFighter / AttackCheck (0x80AC90D4 / 0x80AC9164) with ftProcHitSpecialNPurin (0x80AD1940): the
// roll (ground or air) hitting a fighter loses IC 24001 of its frames, faces the way it rolls and bounces back into SpecialNHitEnd
static void purin_attack(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status != PU_N_ROLL && status != PU_N_ROLL_AIR) return;
    x->ra_int[0] -= brawl_ic_basic_i(w, e, 24001);
    set_lr(e, x->ra_float[10]);
    attack_clear_all(e);
    x->ra_float[9] = 0.0F;
    brawl_change_status(w, e, PU_N_HIT_END);   // (the request is carried out in the frame of the hit: the probe's state frame 0 on it)
    brawl_psa_run_fresh(w, e);
}

// the roll's hit on a fighter leaves the roller unfrozen: the hit's response (purin_attack) takes it into SpecialNHitEnd in the same frame
// (the probe: the attacker's hitlag reads 0 on the hit frame, the victim's 12; claim brawl.purin.rollout-hit)
static bool purin_no_attacker_stop(s32 status) { return status == PU_N_ROLL || status == PU_N_ROLL_AIR; }

// The ball's node rotation outlasts SpecialNHitEnd into the special landing's first frame (the probe's pose on it is still turned to the way the
// ball rolled): kept for that frame (the override's state 2 goes with the next one)
static bool purin_init_common(World *w, Entity *e, s32 status)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (status != 0x19 || x->prev_status != PU_N_HIT_END) return false;
    static const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    f32 r[3] = { x->purin_spin, e->posture.facing < 0 ? 180.0F : 0.0F, 0.0F };
    brawl_node_override_ex(e, 0, pnode(e, 4), BRAWL_NOV_RX | BRAWL_NOV_RY, r, one);
    x->nov[0].on = 2;
    return false;
}

// ref: SpecialNHitEnd::exitStatus (0x80AD18E4): into the special landing, its lag is IC 4037 frames
static bool purin_exit(World *w, Entity *e, s32 status, s32 next)
{
    // ref: the exitStatus of HoldMax / Roll / RollAir (the blink goes unless the other roll follows) and the init of Turn / End / HitEnd
    if ((status == PU_N_HOLD_MAX && next != PU_N_ROLL && next != PU_N_ROLL_AIR) || (status == PU_N_ROLL && next != PU_N_ROLL_AIR) ||
        (status == PU_N_ROLL_AIR && next != PU_N_ROLL))
        fx_blink(w, e, false);
    if (status == PU_N_HIT_END && next == 0x19) {
        brawl_ext(e)->la_float[0] = icf(w, e, 4037);
        return true;
    }
    return false;
}

// The attack log of her statuses (getFtStatusData(0x25, status), read from the purin dump's table: log kind 2 for all): Rollout 19 (0x112 forces,
// the rest go on), Pound 58, Sing 59, Rest 60 (each forcing), Puff Up 61 (0x116 forces). Claim brawl.hit.log-id.
static bool purin_log(s32 status, u8 *id, bool *force)
{
    static const u8 kId[] = { 19, 58, 59, 60, 61, 19, 19, 19, 19, 19, 19, 19, 61, 61 };   // 0x112..0x11F
    static const u8 kForce[] = { 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    if (status < 0x112 || status > 0x11F) return false;
    *id = kId[status - 0x112];
    *force = kForce[status - 0x112];
    return true;
}

const BrawlUniq kBrawlUniqPurin = { .kind = 0x25, .init = purin_init, .exec = purin_exec, .exit = purin_exit, .fixpos = purin_fixpos, .fixpos_pre = purin_fixpos_pre,
                                    .attack = purin_attack, .log = purin_log, .exec_stop = purin_exec_stop,
                                    .no_attacker_stop = purin_no_attacker_stop, .init_common = purin_init_common };
