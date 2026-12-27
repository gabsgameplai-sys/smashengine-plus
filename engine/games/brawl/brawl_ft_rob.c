// brawl_ft_rob.c — R.O.B.'s specials (brawl_uniq.h): Robo Beam (0x112), Arm Rotor (0x113 ground, 0x117 air), Robo Burner (0x114 start, 0x119 flight, 0x11A the
// attack out of it), Gyro (0x115 charge start, 0x11B hold, 0x11C max, 0x11D throw) and the Final Smash's status (0x116, not ported). The classes are
// ft_robot.rel's (module 120 in our dumps, ftRobotStatusUniqProcess*, ftRobotTransactor); read with tools/brawl_lift.py (docs/porting/brawl.md step 4) and
// checked against the Dolphin probe (tests/brawl/sp_rob_*). The Robo Beam article is brawl_art_rob.c. Constants: brawl_article.c kRobotParams (claim
// brawl.rob.params).
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_sound.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum { RB_N = 0x112, RB_S = 0x113, RB_HI_START = 0x114, RB_LW = 0x115, RB_FINAL = 0x116, RB_S_AIR = 0x117, RB_HI = 0x119, RB_HI_ATK = 0x11A,
       RB_LW_HOLD = 0x11B, RB_LW_MAX = 0x11C, RB_LW_THROW = 0x11D };
enum { RB_NECK = 76, RB_WAIST6 = 6, RB_THROWN = 162 };   // skeleton nodes: NeckN, Waist6NCon, ThrowN

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static s32 sit_kind(const Entity *e) { return air(e) ? 2 : 0; }   // Situation.getKind: 0 ground, 2 air
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }   // "+5 &= ~128"
// soKineticUtility::clearUnableEnergy
static void clear_unable(BrawlExt *x, int id)
{
    BrawlEnergy *en = &x->en[id];
    en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
    off(x, id);
}
// Kinetic.getSumSpeed(&{1}): the main energies' (Attribute_Main: motion to stop; the damage push and the outside energies don't count)
static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool on)
{
    if (on) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}

// the fighter's start state (fighter_init): Fighter::onStart (m120:7c5c, 0x8108A9C8) fills the Robo Burner's fuel (LA-Float 21) to IC 4031, and
// ftRobotTransactor::init (0x80AACD8C) puts the beam's charge counter (LA-Float 19) at IC 4004
void brawl_rob_spawn(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->la_float[19] = icf(w, e, 4004) + 1.0F;   // (+1: the lamp changes to the full-charge glow at the probe's tick 898 where IC 4004 + a tick a frame from tick 0 gives 899: one update before the first row; claim brawl.rob.lamp-fx)
    x->la_float[21] = icf(w, e, 4031);
}

// ref: ftRobotTransactor::processUpdateEffectTransact (0x80AAD7EC) + getLampEffectKind (0x80AADDF8): the head lamp's glow follows node IC 24001 (at IC 4011..13), one
// of ef_robot 12 / 13 / 14 by the charge (LA-Float 19: up to IC 4005, over it, from IC 4006), asked again (the old one killed) when the kind changes; the handle
// is LA-Basic 65 and the kind LA-Basic 64. (The costume-5 variants, files 0x125xxxx, are not made: unchecked.) Claim brawl.rob.lamp-fx
static void lamp_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    // (the lamp is first asked for 10 ticks after the entrance is over: the probe's ecNew at 128 for an Entry that ends at 118, ftOwner::getSpycloak)
    if (brawl_cext(e)->status == BST_ENTRY) {
        x->la_int[63] = (s32)w->tick;
        return;
    }
    if (x->la_int[63] && (s32)w->tick < x->la_int[63] + 10) return;
    f32 c = x->la_float[19];
    s32 kind = c <= icf(w, e, 4005) ? 0x24000C : c >= icf(w, e, 4006) ? 0x24000E : 0x24000D;
    if (x->la_int[64] == kind) return;
    if (x->la_int[64]) {
        f32 f[3] = { 0 };
        s32 iv[3] = { x->la_int[64], 1, 1 };
        brawl_gfx_event(w, e, 0x11150000u, f, iv, 3);
    }
    f32 f[10] = { 0 };
    s32 iv[10] = { 0 };
    iv[0] = kind, iv[1] = ici(w, e, 24001), f[2] = icf(w, e, 4011), f[3] = icf(w, e, 4012), f[4] = icf(w, e, 4013), f[8] = 1.0F;
    brawl_gfx_event(w, e, 0x11010000u, f, iv, 10);
    x->la_int[64] = kind;
}

// ref: ftRobot's Fighter::processUpdate (m120:7f78, 0x8108ACE4), every frame out of hitlag: unless the Final Smash (LA-Bit 66) is up, the charge counter
// goes up by one, to IC 4006 (not while LA-Bit 71 is up: processUpdateSpecialNTransact 0x80AAD724); and on the ground the fuel fills by IC 4044 a frame
// while it is under IC 4031 (m120:8ab4, 0x8108B820)
static void rob_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!((x->la_bit[66 / 32] >> (66 % 32)) & 1) && !((x->la_bit[71 / 32] >> (71 % 32)) & 1) && x->la_float[19] < icf(w, e, 4006)) x->la_float[19] += 1.0F;
    if (e->situation == SM_GROUND && x->la_float[21] < icf(w, e, 4031)) x->la_float[21] += icf(w, e, 4044);
    lamp_update(w, e);
}

// --- Arm Rotor (ftRobotStatusUniqProcessSpecialArmSpin, 0x113 the start, 0x117 the spin; ft_robot.rel 0x8108FD28 init, 0x8109024C exec) ---------------------------

// Waist6NCon turned by the spin (RA-Float 9 about x: the arms' turn; RA-Float 7 about y: the stick's lean); the other rotation as posed
static void arm_node(Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    const f32 rot[3] = { x->ra_float[9], x->ra_float[7], 0.0F };
    brawl_node_override_ex(e, 0, RB_WAIST6, BRAWL_NOV_RX | BRAWL_NOV_RY, rot, one);
}

// ref: SpecialArmSpin::initStatus. 0x113: a flick of the stick sideways (|x| from 0.8, the flick's age under 7: the common data's) raises RA-Bit 18 (the smash
// kind: the stronger push); the spin's speed RA-Float 4 starts at IC 4014 and falls by RA-Float 5 (IC 4024) a frame to RA-Float 6 (IC 4027), RA-Basic 1 the
// frames to the next extra press (IC 24004); RA-Bit 17 says the button was let go (a new press may add spin) and RA-Bit 19 is up. 0x117: the energies of
// the spin: in the air the stop energy (mode 6) keeps the summed x and gravity the summed y (at most IC 4016 down), on the ground the stop energy (mode 0)
static void arm_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 sum[2];
    sum_speed(x, sum);
    if (status == RB_S) {
        ra_set(x, 18, false);
        if (sm_absf(x->pad.stick[0]) >= 0.8F && (f32)(x->pad.flick_nr[0] & 255) < 7.0F) ra_set(x, 18, true);
        x->ra_float[4] = icf(w, e, 4014);
        x->ra_float[5] = icf(w, e, 4024);
        x->ra_float[6] = icf(w, e, 4027);
        x->ra_float[7] = 0.0F;
        x->ra_float[9] = 0.0F;
        x->ra_int[0] = 0;
        x->ra_int[1] = ici(w, e, 24004);
        x->ra_int[2] = 0;
        ra_set(x, 17, (x->pad.button & brawl_button_mask(1)) == 0);
        ra_set(x, 19, true);
        ra_set(x, 20, false);
        return;
    }
    if (air(e)) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
        f32 vy = sum[1];
        if (vy < -icf(w, e, 4016)) vy = -icf(w, e, 4016);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
        clear_unable(x, BRAWL_KE_GRAVITY);
    }
    clear_unable(x, BRAWL_KE_CONTROL);
    x->ra_int[3] = sit_kind(e);
}

// ref: SpecialArmSpin::execStatus (0x8109024C), status 0x117 only
static void arm_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 t2[2];
    sum_speed(x, t2);
    f32 lr = (f32)e->posture.facing;
    bool in_air = air(e);
    f32 f29 = t2[0];
    bool change = ra_bit(x, 20);
    if (change) {   // RA-Bit 20 (a push the script asks): the push along the facing, by the kind of flick and the situation
        f32 push = in_air ? icf(w, e, ra_bit(x, 18) ? 4020 : 4019) : icf(w, e, ra_bit(x, 18) ? 4018 : 4017);
        f29 = t2[0] + lr * push;
    }
    if (change || sit_kind(e) != x->ra_int[3]) {   // (or the situation changed: the energies of the new one)
        if (in_air) {
            brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, f29, 0.0F);
            x->en[BRAWL_KE_CONTROL].stable[0] = icf(w, e, 3029) * icf(w, e, 4030);
            x->en[BRAWL_KE_CONTROL].stable[1] = 0.0F;
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, t2[1]);
            clear_unable(x, BRAWL_KE_STOP);
        } else {
            brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, f29, 0.0F);
            clear_unable(x, BRAWL_KE_GRAVITY);
            clear_unable(x, BRAWL_KE_CONTROL);
        }
        ra_set(x, 20, false);
        x->ra_int[3] = sit_kind(e);
    }
    s32 t28 = x->ra_int[0];
    f32 t30 = x->ra_float[4];
    s32 t31 = x->ra_int[1];
    x->ra_int[0] = t28 + 1;
    if (in_air)   // gravity's pull is IC 3023 x IC 4021 for the first IC 24002 frames, then IC 3023
        x->en[BRAWL_KE_GRAVITY].accel[1] = t28 + 1 <= ici(w, e, 24002) ? -icf(w, e, 3023) * icf(w, e, 4021) : -icf(w, e, 3023);
    if (!(x->pad.button & brawl_button_mask(1))) ra_set(x, 17, true);
    f32 f28 = t30;
    s32 r28 = t31;
    if (t31 >= ici(w, e, 24004) && ra_bit(x, 17) && x->ra_int[2] < ici(w, e, 24005) && (x->pad.button & brawl_button_mask(1))) {
        x->ra_int[2] += 1;   // a new press adds IC 4028 to the spin's speed (at most IC 24005 times)
        ra_set(x, 17, false);
        f28 = t30 + icf(w, e, 4028);
        r28 = 0;
    }
    if (r28 < ici(w, e, 24004)) r28 += 1;
    x->ra_int[1] = r28;
    x->ra_float[9] += f28;
    f32 sx = x->pad.stick[0], t50 = x->ra_float[7], f30;
    if (sm_absf(sx) > 0.0F) {
        f32 e1 = t50 + sx * -icf(w, e, 4023) * lr;
        f30 = e1;
        if (sm_absf(e1) > icf(w, e, 4022)) f30 = e1 < 0.0F ? -icf(w, e, 4022) : icf(w, e, 4022);
    } else if (t50 < 0.0F) {
        f30 = t50 + icf(w, e, 4029);
        if (f30 > 0.0F) f30 = 0.0F;
    } else {
        f30 = t50;
        if (t50 > 0.0F) {
            f30 = t50 - icf(w, e, 4029);
            if (f30 < 0.0F) f30 = 0.0F;
        }
    }
    x->ra_float[7] = f30;
    arm_node(e);
    f32 dec = x->ra_float[5];
    if (t28 + 1 >= ici(w, e, 24003)) dec = icf(w, e, 4025);
    x->ra_float[4] = f28 - dec;
}

// --- Robo Burner (ftRobotStatusUniqProcessSpecialBurnerStart 0x114, SpecialBurner 0x119, SpecialBurnerAttack 0x11A; ft_robot.rel 0x81091F78 .. 0x810926A8) -------

static f32 clamp_abs(f32 v, f32 lim) { return sm_absf(v) > lim ? (v < 0.0F ? -lim : lim) : v; }

// the control energy of the flight: mode 11, its speed the horizontal speed it had, the stick's acceleration IC 4039 and its stable speed IC 4040 (m120:bdbc sets
// the pairs at +0x08 and +0x18, [+0x40] the second stick term)
static void burner_control(World *w, Entity *e, f32 vx, bool stable)
{
    BrawlExt *x = brawl_ext(e);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, vx, 0.0F);
    x->en[BRAWL_KE_CONTROL].speed[0] = vx;
    x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    if (stable) {
        x->ctrl_add = icf(w, e, 4039);
        x->en[BRAWL_KE_CONTROL].stable[0] = icf(w, e, 4040);
        x->en[BRAWL_KE_CONTROL].stable[1] = 0.0F;
    }
}

// The flame and the lamp glow of the Robo Burner: ef_robot 10 (0x24000A, the flame) and 2 (0x240002, the lamp), both on node 96 (the pack) turned -90 degrees
// about z (Effect.reqFollow(id, 96, (0,0,0), (0,0,-90), 1.0); Effect.kill(handle, 1, 1)); sound 0x1775 (6005) the thrust. Claim brawl.rob.burner-fx
static void burner_fx(World *w, Entity *e, u32 id)
{
    f32 f[10] = { 0 };
    s32 iv[10] = { 0 };
    iv[0] = (s32)id, iv[1] = 96, f[7] = -90.0F, f[8] = 1.0F, iv[9] = 1;
    brawl_gfx_event(w, e, 0x11010000u, f, iv, 10);
}

static void burner_fx_kill(World *w, Entity *e, u32 id)
{
    f32 f[3] = { 0 };
    s32 iv[3] = { (s32)id, 1, 1 };
    brawl_gfx_event(w, e, 0x11150000u, f, iv, 3);
}

// ref: SpecialBurnerStart::initStatus (0x81091F78): with fuel, gravity takes the vertical speed (at most IC 4035 either way) plus a kick of IC 4032 on the
// ground or IC 4033 when falling, and the control energy the horizontal speed (at most IC 4034 either way); the stop and motion energies go off. Without
// fuel the speeds go on as they were. RA-Bit 18 (the thrust is asked) is up
static void burner_start_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sum[2];
    sum_speed(x, sum);
    ra_set(x, 18, true);
    if (x->la_float[21] > 0.0F) {
        f32 vy = clamp_abs(sum[1], icf(w, e, 4035));
        if (!air(e)) vy += icf(w, e, 4032);
        else if (vy < 0.0F) vy += icf(w, e, 4033);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy);
        burner_control(w, e, clamp_abs(sum[0], icf(w, e, 4034)), true);
        off(x, BRAWL_KE_STOP);
        off(x, BRAWL_KE_MOTION);
        x->ra_float[4] = 0.0F;
        burner_fx(w, e, 0x24000Au);
        burner_fx(w, e, 0x240002u);
    } else {
        burner_control(w, e, sum[0], false);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
    }
    x->la_bit[2] &= ~3u;   // LA-Bit 64 / 65 (the lamp's partial animation)
}

// ref: SpecialBurnerStart::execStatus (0x81092564): the fuel goes by one a frame and gravity pulls up by IC 4036 until the speed reaches IC 4037, then IC 4038
static void burner_start_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->la_float[21] > 0.0F) {
        x->la_float[21] += -1.0F;
        f32 a = icf(w, e, 4036);
        if (x->en[BRAWL_KE_GRAVITY].speed[1] >= icf(w, e, 4037)) a = icf(w, e, 4038);
        x->en[BRAWL_KE_GRAVITY].accel[1] = a;
    }
}

// ref: SpecialBurner::initStatus (0x81090E54): the control energy as in the start (the speed at most IC 4034 forward only), (RA-Bit 19 goes up after its first exec and the lamp's request)
static void burner_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sum[2];
    sum_speed(x, sum);
    f32 vx = sum[0] > icf(w, e, 4034) ? icf(w, e, 4034) : sum[0];
    burner_control(w, e, vx, true);
}

// ref: SpecialBurner / SpecialBurnerAttack execStatus (m120:e5cc, e6d4, ea24): RA-Bit 18 is the thrust: the special button held, or the stick up past IC 3138.
// With it and fuel left gravity pulls up by IC 4036 (IC 4038 once the speed is IC 4037) less IC 4041 and the fuel goes by IC 4046 a frame (1 where IC 4045 is
// 0) in the flight, 1 in the attack's; RA-Bit 21 is the flame. Without it gravity is -IC 4041 and its terminal speed IC 4042
static void burner_exec(World *w, Entity *e, bool flight)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    ra_set(x, 18, (x->pad.button & brawl_button_mask(1)) != 0);
    if (x->pad.stick[1] >= icf(w, e, 3138)) ra_set(x, 18, true);
    if (ra_bit(x, 18) && x->la_float[21] > 0.0F) {
        f32 a = icf(w, e, 4036);
        if (g->speed[1] >= icf(w, e, 4037)) a = icf(w, e, 4038);
        g->accel[1] = a - icf(w, e, 4041);
        if (flight) {
            f32 k = 1.0F;
            if (icf(w, e, 4045) != 0.0F) k = 1.0F * icf(w, e, 4046);
            x->la_float[21] += -k;
        }
        ra_set(x, 21, true);
        if (!ra_bit(x, 22)) {
            brawl_sound_play(w, e, 6005);   // m120:e6d4: the thrust's sound, once
            ra_set(x, 22, true);
        }
    } else {
        g->accel[1] = -icf(w, e, 4041);
        g->stable[1] = icf(w, e, 4042);
        ra_set(x, 21, false);
        if (ra_bit(x, 22)) {
            brawl_sound_stop(w, e, 6005);
            ra_set(x, 22, false);
        }
    }
    // ref: m120:ea24: the flame follows the thrust, the lamp and the flame go with the last of the fuel
    if (ra_bit(x, 21)) {
        if (!ra_bit(x, 20)) {
            burner_fx(w, e, 0x24000Au);
            ra_set(x, 20, true);
        }
    } else if (ra_bit(x, 20)) {
        burner_fx_kill(w, e, 0x24000Au);
        ra_set(x, 20, false);
    }
    if (x->la_float[21] <= 0.0F) {
        if (ra_bit(x, 19)) burner_fx_kill(w, e, 0x240002u);
        if (ra_bit(x, 20)) burner_fx_kill(w, e, 0x24000Au);
    }
}

// ref: the flight's execFixPos (0x81091120, the attack's 0x81091D68): a wall or a ceiling the body touches turns the sideways speed back by IC 4043
static void burner_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->coll.lwall_line >= 0 || e->coll.rwall_line >= 0 || (e->coll.mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL))) x->en[BRAWL_KE_CONTROL].speed[0] = -x->en[BRAWL_KE_CONTROL].speed[0] * icf(w, e, 4043);
}

// --- Gyro (ftRobotStatusUniqProcessSpecialGyro, 0x115 the start, 0x11B the hold, 0x11C the full hold, 0x11D the throw; ft_robot.rel 0x81092814 ..) -----------------

// Link.sendEventNodes(-1, {event, 0}): the fighter's articles' notifyEventLink: 2105 (the hold) puts the Gyro's models in their hold action, 2107 (the throw) puts the
// second one in its end action; 2106 (the full hold) changes nothing the probe shows
static void gyro_event(World *w, Entity *e, s32 event)
{
    Entity *h = brawl_owner_article(w, e, 0), *t = brawl_owner_article(w, e, 2);
    if (event == 2105) {
        if (h) brawl_art_change_status(w, h, 1);
        if (t) brawl_art_change_status(w, t, 1);
    } else if (event == 2107) {
        if (t) brawl_art_change_status(w, t, 2);
    }
}

// ref: SpecialGyro::initStatus. 0x115: RA-Float 4 (the charge that is full) is IC 4047; with fewer Gyros out than IC 24007 the motions are SpecialLwStart (474 on the ground,
// 480 in the air), else the ones without the Gyro (475 / 481) and RA-Bit 19 up (the throw goes at once). 0x11D: the throw's motions 478 / 484 (479 / 485 without the Gyro)
static void gyro_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case RB_LW:
        x->ra_float[4] = icf(w, e, 4047);
        if (brawl_rob_gyro_count(w, e) < ici(w, e, 24007)) {
            x->ra_int[1] = 474;
            x->ra_int[2] = 480;
            ra_set(x, 19, false);
        } else {
            x->ra_int[1] = 475;
            x->ra_int[2] = 481;
            ra_set(x, 19, true);
        }
        break;
    case RB_LW_HOLD: gyro_event(w, e, 2105); break;
    case RB_LW_MAX: gyro_event(w, e, 2106); break;
    case RB_LW_THROW:
        gyro_event(w, e, 2107);
        brawl_gfx_common_remove(w, e, 26);   // (Effect.removeCommon(26), m120:faa8)
        if (ra_bit(x, 19)) {
            x->ra_int[1] = 479;
            x->ra_int[2] = 485;
        } else {
            x->ra_int[1] = 478;
            x->ra_int[2] = 484;
        }
        break;
    default: break;
    }
}

// ref: SpecialGyro::execStatus: the hold charges LA-Float 20 by one a frame up to IC 4047
static void gyro_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == RB_LW_HOLD && x->la_float[20] < icf(w, e, 4047)) x->la_float[20] += 1.0F;
}

// ref: SpecialGyro::exitStatus: to Wait, Fall or an escape the models go (and a full charge makes its common effect); to its own statuses nothing; to any other
// the charge is let go (LA-Float 20 to 0) and the models go. The charge a cancel at full leaves is kept, as the game's
static bool gyro_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    (void)status;
    if (next == RB_LW_HOLD || next == RB_LW_MAX || next == RB_LW_THROW) return true;
    bool known = next == BST_WAIT || next == BST_FALL || next == 0x1F || next == 0x20;
    if (known) {
        if (x->la_float[20] >= icf(w, e, 4047)) brawl_gfx_common_flash(w, e, 26);   // (a full charge let go flashes: reqCommon(26), m120:101f8)
    } else {
        brawl_gfx_common_remove(w, e, 26);
        x->la_float[20] = 0.0F;
    }
    Entity *h = brawl_owner_article(w, e, 0), *t = brawl_owner_article(w, e, 2);
    if (h) brawl_art_remove(w, h);
    if (t) brawl_art_remove(w, t);
    return true;
}

// ref: SpecialGyro::execFixPos (0x81092BFC): in the throw, RA-Bit 17 (the script's release, frame 5) makes the Gyro and puts the charge back to 0
static void gyro_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 17)) return;
    brawl_rob_gyro_make(w, e);
    x->la_float[20] = 0.0F;
    ra_set(x, 17, false);
}

// ref: ftRobotStatusUniqProcessSpecialBeam::initStatus (0x80AADECC): RA-Bit 17 (the aim is live) up, 18 (it falls back) and 19 (the shot is made) down
static bool rob_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (status == RB_N) {
        ra_set(x, 17, true);
        ra_set(x, 18, false);
        ra_set(x, 19, false);
        return true;
    }
    if (status == RB_S || status == RB_S_AIR) {
        arm_init(w, e, status);
        return true;
    }
    if (status == RB_LW || status == RB_LW_HOLD || status == RB_LW_MAX || status == RB_LW_THROW) {
        gyro_init(w, e, status);
        return true;
    }
    if (status == RB_HI_START) {
        burner_start_init(w, e);
        return true;
    }
    if (status == RB_HI) {
        burner_init(w, e);
        burner_exec(w, e, true);
        burner_fx(w, e, 0x240002u);   // (after the exec, RA-Bit 19 up: m120:e0e8)
        ra_set(x, 19, true);
        return true;
    }
    if (status == RB_HI_ATK) {
        ra_set(x, 19, false);
        ra_set(x, 20, false);
        burner_exec(w, e, false);
        burner_fx(w, e, 0x240002u);   // (m120:eeb4: the lamp is asked for after the first exec, its bit is not set)
        return true;
    }
    return false;
}

// ref: ftRobotStatusUniqProcessSpecialBeam::execStatus (0x80AADF54): the aim. While RA-Bit 17 is up the stick's y turns the head (NeckN's x rotation, RA-Float 4,
// degrees, positive down) by IC 4002 a frame of it, held between -IC 4001 and IC 4000; with no stick (or once RA-Bit 18 is up, the aim let go) it falls back
// to 0 by IC 4003 a frame
static void beam_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sy = x->pad.stick[1];
    f32 ang = x->ra_float[4], f29 = ang;
    bool decay = false;
    if (ra_bit(x, 17)) {
        if (sm_absf(-sy) > 0.0F) {
            f32 lim = -sy > 0.0F ? icf(w, e, 4000) : -icf(w, e, 4001);
            f29 = ang + -sy * icf(w, e, 4002);
            if (sm_absf(f29) > sm_absf(lim)) f29 = lim;
            if (ra_bit(x, 18)) decay = true;
        } else decay = true;
    } else if (ra_bit(x, 18)) decay = true;
    if (decay) {
        f32 step = icf(w, e, 4003);
        if (f29 < 0.0F) {
            f29 += step;
            if (f29 > 0.0F) f29 = 0.0F;
        } else if (f29 > 0.0F) {
            f29 -= step;
            if (f29 < 0.0F) f29 = 0.0F;
        }
    }
    const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    const f32 rot[3] = { f29, 0.0F, 0.0F };
    brawl_node_override_ex(e, 0, RB_NECK, BRAWL_NOV_RX, rot, one);
    x->ra_float[4] = f29;
}

static bool rob_exec(World *w, Entity *e, s32 status)
{
    if (status == RB_N) {
        beam_exec(w, e);
        return true;
    }
    if (status == RB_S_AIR) {
        arm_exec(w, e);
        return true;
    }
    if (status == RB_LW_HOLD) {
        gyro_exec(w, e, status);
        return true;
    }
    if (status == RB_HI_START) {
        burner_start_exec(w, e);
        return true;
    }
    if (status == RB_HI || status == RB_HI_ATK) {
        burner_exec(w, e, status == RB_HI);
        return true;
    }
    return false;
}

static bool rob_fixpos(World *w, Entity *e, s32 status)
{
    if (status == RB_LW_THROW) {
        gyro_fixpos(w, e);
        return true;
    }
    if (status == RB_HI || status == RB_HI_ATK) {
        burner_fixpos(w, e);
        return true;
    }
    return false;
}

static bool rob_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status == RB_LW || status == RB_LW_HOLD || status == RB_LW_MAX || status == RB_LW_THROW) return gyro_exit(w, e, status, next);
    if (status == RB_HI || status == RB_HI_ATK) {   // ref: m120:e4c4: the thrust's sound stops with the status
        BrawlExt *x = brawl_ext(e);
        if (ra_bit(x, 22)) brawl_sound_stop(w, e, 6005);
        ra_set(x, 22, false);
        return true;
    }
    return false;
}

// hitlag frames: the nodes as the last frame left them (the spin's execStop)
static bool rob_exec_stop(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status == RB_S_AIR) {
        arm_node(e);
        return true;
    }
    return false;
}

const BrawlUniq kBrawlUniqRob = { .kind = 0x23, .init = rob_init, .exec = rob_exec, .exec_stop = rob_exec_stop, .fixpos = rob_fixpos, .exit = rob_exit, .update = rob_update };
